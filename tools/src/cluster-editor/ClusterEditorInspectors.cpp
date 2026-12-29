#include "cluster-editor/ClusterEditor.h"

namespace WeirdEngine::Tools
{
	void ClusterEditor::renderEmptyInspector()
	{
		ImGui::Spacing();
		ImGui::TextDisabled("Nothing selected");
		ImGui::Separator();
		ImGui::TextWrapped(
			"Active edit mode: %s (press Tab to switch between Dots, Shapes, and Constraints). Use Select [1] to click "
			"elements in the active mode, and press Delete / Backspace / X to remove the selection.",
			editTargetName(m_editTarget));
		ImGui::Spacing();
		ImGui::TextDisabled("Dots: %zu   Links: %zu   Shapes: %zu", m_balls.size(), m_links.size(), m_shapes.size());
		ImGui::Spacing();
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float halfW = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
		if (ImGui::Button("Frame Cluster [F]", ImVec2(halfW, 24.0f)))
		{
			frameCluster();
		}
		ImGui::SameLine();
		if (ImGui::Button("Shapes Tab", ImVec2(halfW, 24.0f)))
		{
			requestSideTab(SideTab::Shapes);
		}
	}

	void ClusterEditor::formatFloatCompact(char* buf, size_t bufSize, float value, int maxDecimals)
	{
		if (bufSize == 0)
		{
			return;
		}
		std::snprintf(buf, bufSize, "%.*f", maxDecimals, value);
		char* dot = std::strchr(buf, '.');
		if (dot == nullptr)
		{
			return;
		}
		size_t len = std::strlen(buf);
		while (len > static_cast<size_t>(dot - buf) + 3 && buf[len - 1] == '0')
		{
			buf[--len] = '\0';
		}
	}

	float ClusterEditor::getLinkStiffness(const ClusterEditor::DistanceLink& link) const
	{
		if (link.type == LinkType::Spring && m_tempRegistry != nullptr &&
			m_tempRegistry->hasComponent<Spring>(link.constraintEntity))
		{
			return m_tempRegistry->getComponent<Spring>(link.constraintEntity).stiffness;
		}
		return SPRING_STIFFNESS;
	}

	float ClusterEditor::getLinkCurrentDistance(const ClusterEditor::DistanceLink& link) const
	{
		if (m_tempRegistry == nullptr || !hasTransform(link.a) || !hasTransform(link.b))
		{
			return link.restDistance;
		}
		const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
		const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
		return glm::length(vec2(tb.position.x - ta.position.x, tb.position.y - ta.position.y));
	}

	std::string ClusterEditor::ballLabel(Entity entity, SimulationID simId) const
	{
		if (m_tempSvc != nullptr && m_tempSvc->names().hasName(entity))
		{
			return m_tempSvc->names().getEntityName(entity);
		}
		if (simId != INVALID_SIMULATION_ID)
		{
			return "#" + std::to_string(simId.id);
		}
		return "e" + std::to_string(static_cast<unsigned int>(entity));
	}

	void ClusterEditor::renderSelectedBallsInspector()
	{
		pruneSelections();
		if (m_selectedBalls.empty())
		{
			renderEmptyInspector();
			return;
		}

		if (m_selectedBalls.size() > 1)
		{
			size_t pinnedCount = 0;
			for (Entity e : m_selectedBalls)
			{
				if (isBallFixed(e))
				{
					++pinnedCount;
				}
			}
			size_t withDotCount = 0;
			unsigned int batchMat = static_cast<unsigned int>((std::clamp)(m_selectedMaterial, 0, 15));
			bool foundFirstMat = false;
			for (Entity e : m_selectedBalls)
			{
				if (m_tempRegistry->hasComponent<Dot>(e))
				{
					++withDotCount;
					if (!foundFirstMat)
					{
						batchMat = m_tempRegistry->getComponent<Dot>(e).materialId;
						foundFirstMat = true;
					}
				}
			}
			ImGui::Text("%zu dots selected", m_selectedBalls.size());
			ImGui::TextDisabled("%zu pinned, %zu free | %zu with Dot renderer", pinnedCount,
								m_selectedBalls.size() - pinnedCount, withDotCount);
			ImGui::Separator();

			const float spacing = ImGui::GetStyle().ItemSpacing.x;
			const float halfW = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
			if (ImGui::Button("Pin All [P]", ImVec2(halfW, 24.0f)))
			{
				pushUndoState();
				for (Entity e : m_selectedBalls)
				{
					if (m_tempRegistry->hasComponent<RigidBody2D>(e))
					{
						auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
						rb.type = BodyType::Fixed;
						rb.isFixed = true;
						m_tempRegistry->setComponentDirty(rb);
					}
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Unpin All", ImVec2(halfW, 24.0f)))
			{
				pushUndoState();
				for (Entity e : m_selectedBalls)
				{
					if (m_tempRegistry->hasComponent<RigidBody2D>(e))
					{
						auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
						rb.type = BodyType::Dynamic;
						rb.isFixed = false;
						m_tempRegistry->setComponentDirty(rb);
					}
				}
			}

			// Batch RigidBody2D Body Type & Mass
			bool hasAnyRb = false;
			BodyType firstType = BodyType::Dynamic;
			bool mixedType = false;
			float firstMass = 1.0f;
			for (Entity e : m_selectedBalls)
			{
				if (!m_tempRegistry->hasComponent<RigidBody2D>(e))
				{
					continue;
				}
				const auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
				if (!hasAnyRb)
				{
					hasAnyRb = true;
					firstType = rb.type;
					firstMass = rb.mass;
				}
				else if (rb.type != firstType)
				{
					mixedType = true;
				}
			}
			if (hasAnyRb)
			{
				ImGui::Spacing();
				const char* bodyTypes[] = {"Dynamic", "Kinematic", "Fixed"};
				const char* preview = mixedType ? "Mixed" : bodyTypes[static_cast<int>(firstType)];
				if (ImGui::BeginCombo("Body Type", preview))
				{
					for (int i = 0; i < 3; ++i)
					{
						const bool isSelected = !mixedType && (static_cast<int>(firstType) == i);
						if (ImGui::Selectable(bodyTypes[i], isSelected))
						{
							pushUndoState();
							const BodyType newType = static_cast<BodyType>(i);
							for (Entity e : m_selectedBalls)
							{
								if (m_tempRegistry->hasComponent<RigidBody2D>(e))
								{
									auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
									rb.type = newType;
									rb.isFixed = (newType == BodyType::Fixed);
									m_tempRegistry->setComponentDirty(rb);
								}
							}
						}
						if (isSelected)
						{
							ImGui::SetItemDefaultFocus();
						}
					}
					ImGui::EndCombo();
				}

				float batchMass = firstMass;
				if (ImGui::DragFloat("Mass", &batchMass, 0.05f, 0.01f, 1000.0f, "%.3f"))
				{
					if (!m_hasUiDragUndo)
					{
						m_uiDragUndoState = captureUndoState();
						m_hasUiDragUndo = true;
					}
					batchMass = (std::clamp)(batchMass, 0.01f, 1000.0f);
					for (Entity e : m_selectedBalls)
					{
						if (m_tempRegistry->hasComponent<RigidBody2D>(e))
						{
							auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
							rb.mass = batchMass;
							m_tempRegistry->setComponentDirty(rb);
						}
					}
				}
				if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
				{
					commitUndoState(m_uiDragUndoState);
					m_hasUiDragUndo = false;
				}
			}

			const bool disableRemoveDots = (withDotCount == 0);
			if (disableRemoveDots)
			{
				ImGui::BeginDisabled();
			}
			if (ImGui::Button("Remove Dot Renderer", ImVec2(halfW, 24.0f)))
			{
				setSelectedBallsDotRenderer(false);
			}
			if (disableRemoveDots)
			{
				ImGui::EndDisabled();
			}
			ImGui::SameLine();
			const bool disableAddDots = (withDotCount == m_selectedBalls.size());
			if (disableAddDots)
			{
				ImGui::BeginDisabled();
			}
			if (ImGui::Button("Add Dot Renderer", ImVec2(halfW, 24.0f)))
			{
				setSelectedBallsDotRenderer(true);
			}
			if (disableAddDots)
			{
				ImGui::EndDisabled();
			}

			if (withDotCount > 0)
			{
				ImGui::Spacing();
				if (Shared::renderMaterialSelector("Material", batchMat, m_tempSvc->materials2D()))
				{
					pushUndoState();
					for (Entity e : m_selectedBalls)
					{
						if (m_tempRegistry->hasComponent<Dot>(e))
						{
							auto& dot = m_tempRegistry->getComponent<Dot>(e);
							dot.materialId = batchMat;
						}
					}
					m_selectedMaterial = static_cast<int>(batchMat);
				}
			}

			if (m_selectedBalls.size() == 2 && !linkExists(m_selectedBalls[0], m_selectedBalls[1]))
			{
				ImGui::Spacing();
				ImGui::SeparatorText("Connect Selected Pair");
				if (ImGui::Button("+ Spring", ImVec2(halfW, 24.0f)))
				{
					addConstraintLink(m_selectedBalls[0], m_selectedBalls[1], LinkType::Spring);
				}
				ImGui::SameLine();
				if (ImGui::Button("+ Distance", ImVec2(halfW, 24.0f)))
				{
					addConstraintLink(m_selectedBalls[0], m_selectedBalls[1], LinkType::Distance);
				}
			}

			ImGui::Spacing();
			ImGui::Separator();
			char delLabel[48]{};
			std::snprintf(delLabel, sizeof(delLabel), "Delete %zu Dots [Del]", m_selectedBalls.size());
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.2f, 0.2f, 1.0f));
			if (ImGui::Button(delLabel, ImVec2(halfW, 24.0f)))
			{
				deleteSelectedBalls();
				return;
			}
			ImGui::PopStyleColor();
			ImGui::SameLine();
			if (ImGui::Button("Deselect", ImVec2(halfW, 24.0f)))
			{
				clearBallSelection();
			}
			return;
		}

		const Entity sel = m_selectedBalls.front();
		if (m_tagBufferEntity != sel)
		{
			m_tagBufferEntity = sel;
			if (m_nameErrorEntity != sel)
			{
				m_nameErrorEntity = INVALID_ENTITY;
				m_nameErrorMsg.clear();
			}
			const std::string currentName = m_tempSvc->names().getEntityName(sel);
			std::snprintf(m_tagBuf, sizeof(m_tagBuf), "%s", currentName.c_str());
			m_newTagBuf[0] = '\0';
		}

		const SimulationID simId = getSimulationId(sel);
		const bool hasDot = m_tempRegistry->hasComponent<Dot>(sel);
		ImGui::Text("Dot: entity %u (#%u)%s", static_cast<unsigned int>(sel), simId.id,
					hasDot ? "" : " [no Dot renderer]");
		ImGui::Separator();

		if (hasTransform(sel))
		{
			auto& t = m_tempRegistry->getComponent<Transform>(sel);
			float pos[2] = {t.position.x, t.position.y};
			if (ImGui::DragFloat2("Position", pos, 0.05f, -500.0f, 500.0f, "%.3f"))
			{
				if (!m_hasUiDragUndo)
				{
					m_uiDragUndoState = captureUndoState();
					m_hasUiDragUndo = true;
				}
				t.position.x = pos[0];
				t.position.y = pos[1];
				m_tempRegistry->setComponentDirty(t);
				ShapeBindingSystem::update(*m_tempRegistry);
			}
			if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
			{
				commitUndoState(m_uiDragUndoState);
				m_hasUiDragUndo = false;
			}
		}

		if (m_tempRegistry->hasComponent<RigidBody2D>(sel))
		{
			auto& rb = m_tempRegistry->getComponent<RigidBody2D>(sel);
			const char* bodyTypes[] = {"Dynamic", "Kinematic", "Fixed"};
			int btype = static_cast<int>(rb.type);
			if (ImGui::Combo("Body Type", &btype, bodyTypes, IM_ARRAYSIZE(bodyTypes)))
			{
				pushUndoState();
				rb.type = static_cast<BodyType>(btype);
				rb.isFixed = (rb.type == BodyType::Fixed);
				m_tempRegistry->setComponentDirty(rb);
			}

			float mass = rb.mass;
			if (ImGui::DragFloat("Mass", &mass, 0.05f, 0.01f, 1000.0f, "%.3f"))
			{
				if (!m_hasUiDragUndo)
				{
					m_uiDragUndoState = captureUndoState();
					m_hasUiDragUndo = true;
				}
				rb.mass = (std::clamp)(mass, 0.01f, 1000.0f);
				m_tempRegistry->setComponentDirty(rb);
			}
			if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
			{
				commitUndoState(m_uiDragUndoState);
				m_hasUiDragUndo = false;
			}
		}

		ImGui::SeparatorText("Dot Renderer");
		bool renderDot = hasDot;
		if (ImGui::Checkbox("Render Dot", &renderDot))
		{
			setBallDotRenderer(sel, renderDot, true);
		}
		if (m_tempRegistry->hasComponent<Dot>(sel))
		{
			auto& dot = m_tempRegistry->getComponent<Dot>(sel);
			unsigned int mat = dot.materialId;
			if (Shared::renderMaterialSelector("Material", mat, m_tempSvc->materials2D()))
			{
				if (dot.materialId != mat)
				{
					pushUndoState();
					dot.materialId = mat;
				}
			}
			if (ImGui::Button("Remove Dot Renderer", ImVec2(-1.0f, 22.0f)))
			{
				setBallDotRenderer(sel, false, true);
			}
		}
		else
		{
			ImGui::TextDisabled("Invisible physics body (no Dot renderer)");
			if (ImGui::Button("+ Add Dot Renderer", ImVec2(-1.0f, 22.0f)))
			{
				setBallDotRenderer(sel, true, true);
			}
		}

		// --- Unique Local Name ---
		ImGui::SeparatorText("Unique Name");
		ImGui::SetNextItemWidth(-1.0f);
		const bool submittedName = ImGui::InputTextWithHint("##name", "name (e.g. head, hand)", m_tagBuf,
															sizeof(m_tagBuf), ImGuiInputTextFlags_EnterReturnsTrue);
		const bool blurredName = ImGui::IsItemDeactivatedAfterEdit();

		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float buttonWidth = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
		const bool applyName = ImGui::Button("Apply Name", ImVec2(buttonWidth, 0.0f)) || submittedName || blurredName;
		ImGui::SameLine();
		const bool removeName = ImGui::Button("Clear Name", ImVec2(buttonWidth, 0.0f));

		if (applyName)
		{
			trySetUniqueEntityName(sel, std::string(m_tagBuf));
		}

		if (removeName)
		{
			if (m_tempSvc->names().hasName(sel))
			{
				pushUndoState();
				m_tempSvc->names().removeName(sel);
			}
			m_tagBuf[0] = '\0';
			if (m_nameErrorEntity == sel)
			{
				m_nameErrorEntity = INVALID_ENTITY;
				m_nameErrorMsg.clear();
			}
		}

		if (m_nameErrorEntity == sel && !m_nameErrorMsg.empty())
		{
			ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.32f, 1.0f), "%s", m_nameErrorMsg.c_str());
		}

		// --- Multi-Tags ---
		ImGui::SeparatorText("Tags");
		const auto& currentTags = m_tempSvc->tags().getTags(sel);
		if (currentTags.empty())
		{
			ImGui::TextDisabled("No tags attached");
		}
		else
		{
			std::string tagToRemove;
			for (const auto& tag : currentTags)
			{
				ImGui::BulletText("%s", tag.c_str());
				ImGui::SameLine();
				std::string btnId = "X##" + tag;
				if (ImGui::SmallButton(btnId.c_str()))
				{
					tagToRemove = tag;
				}
			}
			if (!tagToRemove.empty())
			{
				pushUndoState();
				m_tempSvc->tags().removeTag(sel, tagToRemove);
			}
		}

		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70.0f);
		const bool submittedTag = ImGui::InputTextWithHint("##newTag", "add tag...", m_newTagBuf, sizeof(m_newTagBuf),
														   ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		if ((ImGui::Button("Add Tag", ImVec2(-1.0f, 0.0f)) || submittedTag) && m_newTagBuf[0] != '\0')
		{
			const std::string newTag(m_newTagBuf);
			const auto& tagsNow = m_tempSvc->tags().getTags(sel);
			if (std::find(tagsNow.begin(), tagsNow.end(), newTag) == tagsNow.end())
			{
				pushUndoState();
				m_tempSvc->tags().addTag(sel, newTag);
			}
			m_newTagBuf[0] = '\0';
		}

		// --- Connected Links ---
		std::vector<size_t> connected;
		for (size_t i = 0; i < m_links.size(); ++i)
		{
			if (m_links[i].a == sel || m_links[i].b == sel)
			{
				connected.push_back(i);
			}
		}
		if (!connected.empty())
		{
			ImGui::SeparatorText("Connected Links");
			for (size_t idx : connected)
			{
				const DistanceLink& link = m_links[idx];
				const Entity other = (link.a == sel) ? link.b : link.a;
				const SimulationID otherSim = (link.a == sel) ? link.simulationIdB : link.simulationIdA;
				const std::string linkName =
					m_tempSvc ? m_tempSvc->names().getEntityName(link.constraintEntity) : std::string{};
				char rowBuf[128]{};
				if (!linkName.empty())
				{
					std::snprintf(rowBuf, sizeof(rowBuf), "%s %s (%s)  d=%.2f##conn%zu",
								  (link.type == LinkType::Distance) ? "[D]" : "[S]", linkName.c_str(),
								  ballLabel(other, otherSim).c_str(), link.restDistance, idx);
				}
				else
				{
					std::snprintf(rowBuf, sizeof(rowBuf), "%s %s  d=%.2f##conn%zu",
								  (link.type == LinkType::Distance) ? "[D]" : "[S]", ballLabel(other, otherSim).c_str(),
								  link.restDistance, idx);
				}
				if (ImGui::Selectable(rowBuf, false))
				{
					selectSingleLink(link.constraintEntity);
					return;
				}
				if (ImGui::IsItemHovered())
				{
					m_uiHoveredLink = link.constraintEntity;
				}
			}
		}

		ImGui::Spacing();
		ImGui::Separator();
		const float actionBtnWidth = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.2f, 0.2f, 1.0f));
		if (ImGui::Button("Delete Dot [Del]", ImVec2(actionBtnWidth, 24.0f)))
		{
			pushUndoState();
			removeBall(sel);
			clearBallSelection();
			return;
		}
		ImGui::PopStyleColor();
		ImGui::SameLine();
		if (ImGui::Button("Deselect", ImVec2(actionBtnWidth, 24.0f)))
		{
			clearBallSelection();
		}
	}

	void ClusterEditor::renderSelectedLinkInspector()
	{
		std::vector<size_t> selectedIndices = collectSelectedLinkIndices();
		if (selectedIndices.empty())
		{
			ImGui::TextDisabled("No links selected.");
			return;
		}

		size_t springCount = 0;
		size_t distCount = 0;
		float firstDist = 0.0f;
		float minDist = 0.0f;
		float maxDist = 0.0f;
		float firstK = SPRING_STIFFNESS;
		float minK = STIFFNESS_MAX;
		float maxK = STIFFNESS_MIN;

		for (size_t i = 0; i < selectedIndices.size(); ++i)
		{
			const DistanceLink& link = m_links[selectedIndices[i]];
			if (i == 0)
			{
				firstDist = link.restDistance;
				minDist = link.restDistance;
				maxDist = link.restDistance;
			}
			else
			{
				minDist = (std::min)(minDist, link.restDistance);
				maxDist = (std::max)(maxDist, link.restDistance);
			}

			if (link.type == LinkType::Spring)
			{
				const float k = getLinkStiffness(link);
				if (springCount == 0)
				{
					firstK = k;
					minK = k;
					maxK = k;
				}
				else
				{
					minK = (std::min)(minK, k);
					maxK = (std::max)(maxK, k);
				}
				++springCount;
			}
			else
			{
				++distCount;
			}
		}

		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const bool canSameK = (springCount > 0);
		if (canSameK)
		{
			if (ImGui::SmallButton("Select Same k"))
			{
				selectSpringsBySimilarStiffness(firstK);
				selectedIndices = collectSelectedLinkIndices();
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Select all springs with matching stiffness k");
			}
			ImGui::SameLine();
		}
		if (ImGui::SmallButton("Deselect"))
		{
			clearLinkSelection();
			return;
		}

		// Sync text edit buffers whenever selection or external drag values change.
		const Entity primaryConstraint = m_links[selectedIndices[0]].constraintEntity;
		const bool selChanged =
			(m_syncedLinkPrimary != primaryConstraint) || (m_syncedLinkSelCount != selectedIndices.size());
		if (!m_distTextActive && (selChanged || std::abs(m_syncedLinkDist - firstDist) > 1e-4f))
		{
			formatFloatCompact(m_linkDistInputBuf, sizeof(m_linkDistInputBuf), firstDist, 3);
			m_syncedLinkDist = firstDist;
		}
		if (!m_stiffTextActive && (selChanged || std::abs(m_syncedLinkK - firstK) > 1e-6f))
		{
			formatFloatCompact(m_linkStiffInputBuf, sizeof(m_linkStiffInputBuf), firstK, 5);
			m_syncedLinkK = firstK;
		}
		m_syncedLinkPrimary = primaryConstraint;
		m_syncedLinkSelCount = selectedIndices.size();

		if (selectedIndices.size() == 1)
		{
			const DistanceLink& only = m_links[selectedIndices[0]];
			const std::string labelA = ballLabel(only.a, only.simulationIdA);
			const std::string labelB = ballLabel(only.b, only.simulationIdB);
			const float curLen = getLinkCurrentDistance(only);
			ImGui::Text("%s <-> %s", labelA.c_str(), labelB.c_str());
			ImGui::SameLine();
			ImGui::TextDisabled("(cur %.3f)", curLen);

			const Entity linkEnt = only.constraintEntity;
			if (m_linkNameEntity != linkEnt)
			{
				m_linkNameEntity = linkEnt;
				if (m_nameErrorEntity != linkEnt)
				{
					m_nameErrorEntity = INVALID_ENTITY;
					m_nameErrorMsg.clear();
				}
				const std::string curName =
					m_tempSvc->names().hasName(linkEnt) ? m_tempSvc->names().getEntityName(linkEnt) : "";
				std::snprintf(m_linkNameBuf, sizeof(m_linkNameBuf), "%s", curName.c_str());
			}

			ImGui::SeparatorText("Unique Name");
			ImGui::SetNextItemWidth(-1.0f);
			const bool submittedLinkName =
				ImGui::InputTextWithHint("##linkName", "name (e.g. neck, spine)", m_linkNameBuf, sizeof(m_linkNameBuf),
										 ImGuiInputTextFlags_EnterReturnsTrue);
			const bool blurredLinkName = ImGui::IsItemDeactivatedAfterEdit();
			const float nameBtnW = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
			const bool applyLinkName =
				ImGui::Button("Apply Name##LinkName", ImVec2(nameBtnW, 0.0f)) || submittedLinkName || blurredLinkName;
			ImGui::SameLine();
			const bool clearLinkName = ImGui::Button("Clear Name##LinkName", ImVec2(nameBtnW, 0.0f));
			if (applyLinkName)
			{
				trySetUniqueEntityName(linkEnt, std::string(m_linkNameBuf));
			}
			if (clearLinkName)
			{
				if (m_tempSvc->names().hasName(linkEnt))
				{
					pushUndoState();
					m_tempSvc->names().removeName(linkEnt);
				}
				m_linkNameBuf[0] = '\0';
				if (m_nameErrorEntity == linkEnt)
				{
					m_nameErrorEntity = INVALID_ENTITY;
					m_nameErrorMsg.clear();
				}
			}
			if (m_nameErrorEntity == linkEnt && !m_nameErrorMsg.empty())
			{
				ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.32f, 1.0f), "%s", m_nameErrorMsg.c_str());
			}
			ImGui::Spacing();
		}
		else
		{
			ImGui::Text("%zu links (%zu Spring, %zu Dist)", selectedIndices.size(), springCount, distCount);
		}

		// Type switch across all selected links.
		const float halfW = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
		const bool allSprings = (springCount == selectedIndices.size());
		const bool allDists = (distCount == selectedIndices.size());
		if (allSprings)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.42f, 0.14f, 1.0f));
		}
		if (ImGui::Button("Spring", ImVec2(halfW, 22.0f)) && !allSprings)
		{
			pushUndoState();
			const float targetK = (springCount > 0) ? firstK : SPRING_STIFFNESS;
			for (size_t idx : selectedIndices)
			{
				if (m_links[idx].type != LinkType::Spring)
				{
					rebuildLinkConstraint(m_links[idx], LinkType::Spring, targetK);
				}
			}
			m_syncedLinkK = -1.0f;
		}
		if (allSprings)
		{
			ImGui::PopStyleColor();
		}
		ImGui::SameLine();
		if (allDists)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.45f, 0.65f, 1.0f));
		}
		if (ImGui::Button("Distance", ImVec2(halfW, 22.0f)) && !allDists)
		{
			pushUndoState();
			for (size_t idx : selectedIndices)
			{
				if (m_links[idx].type != LinkType::Distance)
				{
					rebuildLinkConstraint(m_links[idx], LinkType::Distance, SPRING_STIFFNESS);
				}
			}
		}
		if (allDists)
		{
			ImGui::PopStyleColor();
		}

		// Rest Distance exact editing
		ImGui::Spacing();
		const bool distUniform = (maxDist - minDist) <= 0.001f;
		if (!distUniform)
		{
			ImGui::Text("Rest Distance (mixed %.2f .. %.2f)", minDist, maxDist);
		}
		else
		{
			ImGui::Text("Rest Distance");
		}

		const float dragMinDist = (springCount == 0) ? BALL_DIAMETER : MIN_LINK_DISTANCE;
		float dragDist = firstDist;
		ImGui::SetNextItemWidth(-1.0f);
		if (ImGui::DragFloat("##selDistDrag", &dragDist, 0.01f, dragMinDist, MAX_LINK_DISTANCE,
							 distUniform ? "%.3f" : "~ %.3f"))
		{
			if (!m_hasUiDragUndo)
			{
				m_uiDragUndoState = captureUndoState();
				m_hasUiDragUndo = true;
			}
			for (size_t idx : selectedIndices)
			{
				m_links[idx].restDistance =
					(std::clamp)(dragDist, minAllowedLinkDistance(m_links[idx].type), MAX_LINK_DISTANCE);
				applyLinkDistance(m_links[idx]);
			}
		}
		if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
		{
			commitUndoState(m_uiDragUndoState);
			m_hasUiDragUndo = false;
		}

		const float exactW = (std::max)(80.0f, ImGui::GetContentRegionAvail().x - 95.0f - spacing);
		ImGui::SetNextItemWidth(exactW);
		const bool distEnter =
			ImGui::InputTextWithHint("##selDistInput", "exact dist", m_linkDistInputBuf, sizeof(m_linkDistInputBuf),
									 ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue);
		m_distTextActive = ImGui::IsItemActive();
		const bool distBlurCommit = ImGui::IsItemDeactivatedAfterEdit();
		if (distEnter || distBlurCommit)
		{
			char* endPtr = nullptr;
			const float parsed = std::strtof(m_linkDistInputBuf, &endPtr);
			if (endPtr != m_linkDistInputBuf && std::isfinite(parsed))
			{
				pushUndoState();
				for (size_t idx : selectedIndices)
				{
					m_links[idx].restDistance =
						(std::clamp)(parsed, minAllowedLinkDistance(m_links[idx].type), MAX_LINK_DISTANCE);
					applyLinkDistance(m_links[idx]);
				}
				m_syncedLinkDist = -1.0f;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Match Cur", ImVec2(-1.0f, 0.0f)))
		{
			pushUndoState();
			for (size_t idx : selectedIndices)
			{
				resizeLinkToCurrentDistance(m_links[idx]);
			}
			m_syncedLinkDist = -1.0f;
		}
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Set rest distance to current distance between endpoints");
		}

		// Fine distance nudges
		const float nudgeVals[4] = {-0.1f, -0.01f, 0.01f, 0.1f};
		const char* nudgeLabels[4] = {"-0.1", "-0.01", "+0.01", "+0.1"};
		const float nudgeW = (ImGui::GetContentRegionAvail().x - spacing * 3.0f) * 0.25f;
		for (int i = 0; i < 4; ++i)
		{
			if (i > 0)
			{
				ImGui::SameLine();
			}
			if (ImGui::Button(nudgeLabels[i], ImVec2(nudgeW, 20.0f)))
			{
				pushUndoState();
				for (size_t idx : selectedIndices)
				{
					m_links[idx].restDistance =
						(std::clamp)(m_links[idx].restDistance + nudgeVals[i],
									 minAllowedLinkDistance(m_links[idx].type), MAX_LINK_DISTANCE);
					applyLinkDistance(m_links[idx]);
				}
				m_syncedLinkDist = -1.0f;
			}
		}

		// Exact Stiffness controls (when springs are selected)
		if (springCount > 0)
		{
			ImGui::Spacing();
			const ImU32 kColU32 = stiffnessToColor(firstK, 255);
			const ImVec4 kColVec = ImGui::ColorConvertU32ToFloat4(kColU32);
			ImGui::ColorButton("##kSwatch", kColVec, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
							   ImVec2(14.0f, 14.0f));
			ImGui::SameLine();
			const bool kUniform = (maxK - minK) <= 1e-5f;
			if (!kUniform)
			{
				ImGui::Text("Stiffness k (%.4f .. %.4f)", minK, maxK);
			}
			else
			{
				ImGui::Text("Stiffness (k)");
			}

			float sliderK = firstK;
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::SliderFloat("##selKLog", &sliderK, STIFFNESS_MIN, STIFFNESS_MAX, kUniform ? "%.4f" : "~ %.4f",
								   ImGuiSliderFlags_Logarithmic))
			{
				const float clampedK = (std::clamp)(sliderK, STIFFNESS_MIN, STIFFNESS_MAX);
				if (std::abs(clampedK - firstK) > 1e-6f || !kUniform)
				{
					if (!m_hasUiDragUndo)
					{
						m_uiDragUndoState = captureUndoState();
						m_hasUiDragUndo = true;
					}
					for (size_t idx : selectedIndices)
					{
						if (m_links[idx].type == LinkType::Spring)
						{
							rebuildLinkConstraint(m_links[idx], LinkType::Spring, clampedK);
						}
					}
				}
			}
			if (ImGui::IsItemDeactivatedAfterEdit() && m_hasUiDragUndo)
			{
				commitUndoState(m_uiDragUndoState);
				m_hasUiDragUndo = false;
			}

			ImGui::SetNextItemWidth(-1.0f);
			const bool stiffEnter = ImGui::InputTextWithHint(
				"##selKInput", "exact k (0.001 - 1.0, Enter)", m_linkStiffInputBuf, sizeof(m_linkStiffInputBuf),
				ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue);
			m_stiffTextActive = ImGui::IsItemActive();
			const bool stiffBlurCommit = ImGui::IsItemDeactivatedAfterEdit();
			if (stiffEnter || stiffBlurCommit)
			{
				char* endPtr = nullptr;
				const float parsed = std::strtof(m_linkStiffInputBuf, &endPtr);
				if (endPtr != m_linkStiffInputBuf && std::isfinite(parsed))
				{
					const float clampedK = (std::clamp)(parsed, STIFFNESS_MIN, STIFFNESS_MAX);
					pushUndoState();
					for (size_t idx : selectedIndices)
					{
						if (m_links[idx].type == LinkType::Spring)
						{
							rebuildLinkConstraint(m_links[idx], LinkType::Spring, clampedK);
						}
					}
					m_syncedLinkK = -1.0f;
				}
			}

			const float presets[6] = {0.002f, 0.01f, 0.05f, 0.15f, 0.5f, 1.0f};
			const char* presetLabels[6] = {"0.002", "0.01", "0.05", "0.15", "0.5", "1.0"};
			const float presetW = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
			for (int i = 0; i < 6; ++i)
			{
				if (i % 3 != 0)
				{
					ImGui::SameLine();
				}
				const bool match = kUniform && std::abs(firstK - presets[i]) <= presets[i] * 0.04f;
				if (match)
				{
					ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.52f, 0.62f, 1.0f));
				}
				if (ImGui::Button(presetLabels[i], ImVec2(presetW, 20.0f)))
				{
					pushUndoState();
					for (size_t idx : selectedIndices)
					{
						if (m_links[idx].type == LinkType::Spring)
						{
							rebuildLinkConstraint(m_links[idx], LinkType::Spring, presets[i]);
						}
					}
					m_syncedLinkK = -1.0f;
				}
				if (match)
				{
					ImGui::PopStyleColor();
				}
			}
		}

		if (m_hasUiDragUndo && !ImGui::IsAnyItemActive())
		{
			commitUndoState(m_uiDragUndoState);
			m_hasUiDragUndo = false;
		}

		ImGui::Spacing();
		char delLabel[48]{};
		std::snprintf(delLabel, sizeof(delLabel), "Delete Selected (%zu)", selectedIndices.size());
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.2f, 0.2f, 1.0f));
		if (ImGui::Button(delLabel, ImVec2(-1.0f, 22.0f)))
		{
			deleteSelectedLinks();
		}
		ImGui::PopStyleColor();
	}

	std::string ClusterEditor::formatBallLabel(Entity e) const
	{
		if (m_tempSvc && m_tempSvc->names().hasName(e))
		{
			return m_tempSvc->names().getEntityName(e) + " (#" + std::to_string(e.id) + ")";
		}
		for (size_t i = 0; i < m_balls.size(); ++i)
		{
			if (m_balls[i].entity == e)
			{
				return "Dot " + std::to_string(i) + " (#" + std::to_string(e.id) + ")";
			}
		}
		return "Entity #" + std::to_string(e.id);
	}

	std::string ClusterEditor::formatShapeLabel(Entity e) const
	{
		if (m_tempSvc && m_tempSvc->names().hasName(e))
		{
			return m_tempSvc->names().getEntityName(e) + " (#" + std::to_string(e.id) + ")";
		}
		if (m_tempRegistry && m_tempSvc && m_tempRegistry->isEntityAlive(e) && m_tempRegistry->hasComponent<Shape>(e))
		{
			const auto& s = m_tempRegistry->getComponent<Shape>(e);
			return Shared::getShapeDisplayName(s, m_tempSvc->shapes()) + " (#" + std::to_string(e.id) + ")";
		}
		return "Shape #" + std::to_string(e.id);
	}

	std::string ClusterEditor::describeEntityForNameError(Entity e) const
	{
		for (const auto& b : m_balls)
		{
			if (b.entity == e)
			{
				return "Dot " + formatBallLabel(e);
			}
		}
		for (Entity shapeEnt : m_shapes)
		{
			if (shapeEnt == e)
			{
				return "Shape " + formatShapeLabel(e);
			}
		}
		for (const auto& link : m_links)
		{
			if (link.constraintEntity == e)
			{
				return "Constraint " + ballLabel(link.a, link.simulationIdA) + "<->" +
					   ballLabel(link.b, link.simulationIdB) + " (#" + std::to_string(e.id) + ")";
			}
		}
		return "Entity #" + std::to_string(e.id);
	}

	bool ClusterEditor::trySetUniqueEntityName(Entity entity, const std::string& newName)
	{
		if (m_tempSvc == nullptr || !isValidEntityId(entity))
		{
			return false;
		}

		const std::string oldName = m_tempSvc->names().getEntityName(entity);
		if (newName == oldName)
		{
			if (m_nameErrorEntity == entity)
			{
				m_nameErrorEntity = INVALID_ENTITY;
				m_nameErrorMsg.clear();
			}
			return true;
		}

		if (!newName.empty())
		{
			const Entity existing = m_tempSvc->names().getEntityByName(newName);
			if (existing != MAX_ENTITIES && existing != INVALID_ENTITY && existing != entity &&
				m_tempRegistry != nullptr && m_tempRegistry->isEntityAlive(existing))
			{
				m_nameErrorEntity = entity;
				m_nameErrorMsg =
					"Name '" + newName + "' is already used by " + describeEntityForNameError(existing) + ".";
				return false;
			}
		}

		pushUndoState();
		if (newName.empty())
		{
			m_tempSvc->names().removeName(entity);
		}
		else
		{
			m_tempSvc->names().setName(entity, newName);
		}
		if (m_nameErrorEntity == entity)
		{
			m_nameErrorEntity = INVALID_ENTITY;
			m_nameErrorMsg.clear();
		}
		return true;
	}

	void ClusterEditor::renderSelectedShapeInspector()
	{
		if (!isValidEntityId(m_selectedShape) || !m_tempRegistry->isEntityAlive(m_selectedShape) ||
			!m_tempRegistry->hasComponent<Shape>(m_selectedShape))
		{
			return;
		}
		if (m_shapeNameEntity != m_selectedShape)
		{
			m_shapeNameEntity = m_selectedShape;
			if (m_nameErrorEntity != m_selectedShape)
			{
				m_nameErrorEntity = INVALID_ENTITY;
				m_nameErrorMsg.clear();
			}
			const std::string curName =
				m_tempSvc->names().hasName(m_selectedShape) ? m_tempSvc->names().getEntityName(m_selectedShape) : "";
			std::snprintf(m_shapeNameBuf, sizeof(m_shapeNameBuf), "%s", curName.c_str());
		}
		const bool submittedShapeName = ImGui::InputText("Local Name##ShapeName", m_shapeNameBuf,
														 sizeof(m_shapeNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
		if (submittedShapeName || ImGui::IsItemDeactivatedAfterEdit())
		{
			trySetUniqueEntityName(m_selectedShape, std::string(m_shapeNameBuf));
		}
		if (m_nameErrorEntity == m_selectedShape && !m_nameErrorMsg.empty())
		{
			ImGui::TextColored(ImVec4(0.96f, 0.42f, 0.32f, 1.0f), "%s", m_nameErrorMsg.c_str());
		}

		const Entity camEntity = m_tempSvc->render().getCameraEntity();
		Shared::ShapeInspectorCallbacks shapeCb;
		shapeCb.syncTransformOnPosDrag = false;
		shapeCb.onBeforeEdit = [&]() { pushUndoState(); };
		shapeCb.onModified = [&](uint32_t) { m_tempSvc->render().forceShaderRefresh2D(); };
		shapeCb.onEditCustomShape = [&](const std::string& filePath)
		{ ToolsSession::getInstance().openShapeInEditor(*m_tempSvc, SCENE_CLUSTER_EDITOR, filePath); };
		shapeCb.onReloadCustomShape = [&](const std::string& filePath)
		{
			m_tempSvc->shapes().reloadCustomShape(filePath);
			m_tempSvc->render().forceShaderRefresh2D();
		};
		shapeCb.onRemoveShape = [&](Entity ent)
		{
			pushUndoState();
			removeShapeEntity(ent);
		};
		shapeCb.onSetLayer = [&](Entity ent, uint16_t newLayer)
		{
			pushUndoState();
			if (Shared::setShapeLayer(*m_tempRegistry, ent, newLayer, camEntity, &m_tempSvc->serialization()))
			{
				rebuildShapesOrder();
				m_tempSvc->render().forceShaderRefresh2D();
			}
		};
		shapeCb.onMoveOrder = [&](Entity ent, int delta)
		{
			pushUndoState();
			if (Shared::moveShapeOrderInLayer(*m_tempRegistry, ent, delta, camEntity, &m_tempSvc->serialization()))
			{
				rebuildShapesOrder();
				m_tempSvc->render().forceShaderRefresh2D();
			}
		};
		shapeCb.onMoveToEdge = [&](Entity ent, bool toEnd)
		{
			pushUndoState();
			if (Shared::moveShapeToLayerEdge(*m_tempRegistry, ent, toEnd, camEntity, &m_tempSvc->serialization()))
			{
				rebuildShapesOrder();
				m_tempSvc->render().forceShaderRefresh2D();
			}
		};

		Shared::renderShapeInspector(m_selectedShape, *m_tempRegistry, *m_tempSvc, m_tempSvc->render().getContext2D(),
									 m_shapeInspectorState, shapeCb);

		Shared::ShapeBindingInspectorCallbacks bindCb;
		bindCb.onBeforeEdit = [&]() { pushUndoState(); };
		bindCb.onModified = [&]() { m_tempSvc->render().forceShaderRefresh2D(); };
		bindCb.getCandidates = [&]() -> std::vector<Shared::ShapeBindingCandidate>
		{
			std::vector<Shared::ShapeBindingCandidate> out;
			out.reserve(m_balls.size());
			for (const auto& b : m_balls)
			{
				if (m_tempRegistry->isEntityAlive(b.entity) && hasTransform(b.entity))
				{
					out.push_back({b.entity, formatBallLabel(b.entity)});
				}
			}
			return out;
		};
		bindCb.getShapeCandidates = [&]() -> std::vector<Shared::ShapeBindingCandidate>
		{
			std::vector<Shared::ShapeBindingCandidate> out;
			out.reserve(m_shapes.size());
			for (Entity se : m_shapes)
			{
				if (se != m_selectedShape && m_tempRegistry->isEntityAlive(se) &&
					m_tempRegistry->hasComponent<Shape>(se))
				{
					out.push_back({se, formatShapeLabel(se)});
				}
			}
			return out;
		};
		bindCb.onStartViewportPick = [&](const Shared::ShapeBindingPickRequest& req) { m_bindingPick = req; };

		Shared::renderShapeBindingInspector(m_selectedShape, *m_tempRegistry, *m_tempSvc, &m_bindingPick, bindCb);
	}

} // namespace WeirdEngine::Tools

#include "scene-editor/SceneEditor.h"

#include "ToolsSession.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-engine/systems/ShapeBindingSystem.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <imgui.h>

namespace WeirdEngine
{
	using namespace Tools::SceneEd;

	SceneEditor::SceneEditor()
		: m_sceneOps(m_context)
		, m_toolsMgr(m_context, m_sceneOps)
	{
	}

	void SceneEditor::onStart(Registry& registry, ServiceProvider& services)
	{
		m_context.scene = this;
		m_context.registry = &registry;
		m_context.services = &services;
		m_context.simulation2D = &m_simulation2D;
		m_context.worldRenderContext = &m_2DWorldRenderContext;
		m_context.uiRenderContext = &m_UIRenderContext;

		services.render().setWorldSmoothFactor(0.5f);

		// Turn OFF debug input so clicking in the viewport does NOT spawn physics test balls!
		m_context.services->debug().setDebugInput(false);
		m_context.services->debug().setDebugFly(false);
		m_simulation2D.resume();
		m_simulation2D.setGravity(0.0f);
		m_simulation2D.setDamping(1.0f);

		services.render().getBackground().parallax = 1.0f;

		auto& cam = m_context.registry->getComponent<Transform>(m_context.services->render().getCameraEntity());
		cam.position = vec3(0.0f, 0.0f, 35.0f);

		// Initialize default materials if none exist
		for (size_t i = 0; i < 16; ++i)
		{
			auto& mat = m_context.services->materials2D().createMaterial("mat_" + std::to_string(i));
			if (i < ColorPalette::Default.size())
			{
				mat.color = WeirdEngine::vec4(ColorPalette::Default[i], 1.0f);
			}
		}

		// Load project configuration
		m_context.project.loadConfig();

		auto openDefaultOrActiveProject = [&]()
		{
			const std::string& activeProj = Tools::ToolsSession::getInstance().getActiveProjectRoot();
			if (!activeProj.empty() && std::filesystem::exists(activeProj))
			{
				m_context.project.open(activeProj);
			}
			else if (!m_context.project.getLastProject().empty() &&
					 std::filesystem::exists(m_context.project.getLastProject()))
			{
				m_context.project.open(m_context.project.getLastProject());
			}
			else if (std::filesystem::exists("examples/sample-scenes/assets"))
			{
				m_context.project.open("examples/sample-scenes");
			}
			else if (std::filesystem::exists("../examples/sample-scenes/assets"))
			{
				m_context.project.open("../examples/sample-scenes");
			}
			else if (std::filesystem::exists("../../examples/sample-scenes/assets"))
			{
				m_context.project.open("../../examples/sample-scenes");
			}
		};

		auto syncResourceBasePath = [&]()
		{
			if (m_context.project.isOpen())
			{
				services.resources().setAssetsBasePath(m_context.project.getAssetsPath().generic_string() + "/");
			}
		};

		auto& session = Tools::ToolsSession::getInstance();
		Tools::ToolLaunchRequest launch = session.consumeSceneLaunchRequest();

		if (launch.mode == Tools::ToolLaunchRequest::Mode::OpenProject && !launch.path.empty())
		{
			m_context.project.open(launch.path);
			syncResourceBasePath();
			m_sceneOps.loadLastSceneForProject();
		}
		else if (launch.mode == Tools::ToolLaunchRequest::Mode::OpenFile && !launch.path.empty())
		{
			std::string detectedProject = Tools::ToolsSession::detectProjectRootFromAssetPath(launch.path);
			if (!detectedProject.empty() && std::filesystem::exists(detectedProject))
			{
				m_context.project.open(detectedProject);
			}
			else
			{
				openDefaultOrActiveProject();
			}
			syncResourceBasePath();
			if (std::filesystem::exists(launch.path))
			{
				m_sceneOps.loadScene(launch.path);
			}
		}
		else if (launch.mode == Tools::ToolLaunchRequest::Mode::NewEmpty)
		{
			openDefaultOrActiveProject();
			syncResourceBasePath();
		}
		else if (session.sceneState().hasState)
		{
			restoreSessionState();
			syncResourceBasePath();
		}
		else
		{
			openDefaultOrActiveProject();
			syncResourceBasePath();
			m_sceneOps.loadLastSceneForProject();
		}

		m_sceneOps.syncAllConstraintsClusterMembership();
		m_sceneOps.resetUndoBaseline(m_context.isSceneDirty);

		const Tools::PendingSceneExit pendingExit = session.consumePendingReturnExit();
		if (pendingExit == Tools::PendingSceneExit::MainMenu)
		{
			m_sceneOps.confirmIfDirty(
				[this]()
				{
					if (m_context.services)
						Tools::ToolsSession::getInstance().navigateToMainMenu(*m_context.services);
				});
		}
		else if (pendingExit == Tools::PendingSceneExit::Quit)
		{
			m_sceneOps.confirmIfDirty([]() { Tools::ToolsSession::requestApplicationQuit(); });
		}
	}

	void SceneEditor::onUpdate(Registry& registry, ServiceProvider& services)
	{
		m_context.scene = this;
		m_context.registry = &registry;
		m_context.services = &services;
		m_context.simulation2D = &m_simulation2D;
		m_context.worldRenderContext = &m_2DWorldRenderContext;
		m_context.uiRenderContext = &m_UIRenderContext;

		const std::string prevProjectRoot =
			m_context.project.isOpen() ? m_context.project.getRoot().string() : std::string();
		m_context.project.pollDialogs();
		if (m_context.project.isOpen() && m_context.project.getRoot().string() != prevProjectRoot)
		{
			services.resources().setAssetsBasePath(m_context.project.getAssetsPath().generic_string() + "/");
			if (!m_sceneOps.loadLastSceneForProject() && !prevProjectRoot.empty())
			{
				m_sceneOps.newScene();
			}
		}
		m_sceneOps.pollFileActions();
		Tools::ToolsSession::getInstance().projectRunner().update();

		const bool isWindowFocused = (SDL_GetKeyboardFocus() != nullptr);
		if (isWindowFocused && !m_wasWindowFocused && m_context.project.isOpen())
		{
			m_context.project.scanAssets();
			m_sceneOps.refreshMissingAssets(false);
		}
		m_wasWindowFocused = isWindowFocused;

		auto now = std::chrono::steady_clock::now();
		if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m_context.lastAssetPollTime).count() >= 250)
		{
			m_context.lastAssetPollTime = now;
			m_toolsMgr.pollAssetModifications();
		}

		m_viewport.handleHotkeys(m_context, m_sceneOps);
		m_viewport.handleCameraInput(m_context);
		const bool wasDragMoved = m_context.dragHasMoved;
		m_viewport.handleViewportMouseInput(m_context, m_sceneOps);
		m_viewport.handleArrowKeyNudge(m_context, m_sceneOps);
		m_sceneOps.noteViewportDragState(wasDragMoved || m_context.dragHasMoved);
	}

	void SceneEditor::onDestroy(Registry& registry, ServiceProvider& services)
	{
		m_context.scene = this;
		m_context.registry = &registry;
		m_context.services = &services;
		m_context.simulation2D = &m_simulation2D;
		m_context.worldRenderContext = &m_2DWorldRenderContext;
		m_context.uiRenderContext = &m_UIRenderContext;
		m_inspector.releaseResources();
		if (Tools::ToolsSession::getInstance().shouldPreserveSceneSessionOnExit())
		{
			saveSessionState();
		}
		else
		{
			Tools::ToolsSession::getInstance().clearSceneState();
		}
	}

	void SceneEditor::saveSessionState()
	{
		if (m_context.isSimulating)
		{
			m_sceneOps.toggleSimulation();
		}

		auto& state = Tools::ToolsSession::getInstance().sceneState();
		state.hasState = true;
		state.projectRoot = m_context.project.isOpen() ? m_context.project.getRoot().string() : std::string();
		state.currentScenePath = m_context.currentScenePath;
		state.isSceneDirty = m_context.isSceneDirty;
		state.gridEnabled = m_context.gridEnabled;
		state.gridSnap = m_context.gridSnap;
		state.gridSize = m_context.gridSize;
		state.playGravity = m_context.playGravity;
		state.playDamping = m_context.playDamping;
		state.selectIndividualClusterEntities = m_context.selectIndividualClusterEntities;
		state.clusterAssetWriteTimes = m_context.clusterAssetWriteTimes;

		Entity camEntity = m_context.services->render().getCameraEntity();
		if (m_context.registry->hasComponent<Transform>(camEntity))
		{
			state.cameraPosition = m_context.registry->getComponent<Transform>(camEntity).position;
		}

		state.savedGroups.clear();
		for (const auto& g : m_context.groups)
		{
			Tools::SavedEditorGroup sg;
			sg.id = g.id;
			sg.name = g.name;
			sg.clusterIds = g.clusterIds;
			for (Entity e : g.entities)
			{
				if (m_context.registry->isEntityAlive(e) && e != m_mainCamera && m_serializationBlacklist.count(e) == 0)
				{
					sg.entityIds.push_back(static_cast<uint32_t>(e));
				}
			}
			state.savedGroups.push_back(std::move(sg));
		}

		if (state.tempSessionFilePath.empty())
		{
			state.tempSessionFilePath = Tools::ToolsSession::getSceneTempSessionPath();
		}
		SceneSerializer::save(*this, state.tempSessionFilePath);
	}

	void SceneEditor::restoreSessionState()
	{
		const auto& state = Tools::ToolsSession::getInstance().sceneState();
		if (!state.projectRoot.empty() && std::filesystem::exists(state.projectRoot))
		{
			m_context.project.open(state.projectRoot);
		}
		if (m_context.project.isOpen())
		{
			m_context.services->resources().setAssetsBasePath(m_context.project.getAssetsPath().generic_string() + "/");
		}

		std::unordered_map<Entity, Entity> newToSaved;
		if (!state.tempSessionFilePath.empty() && std::filesystem::exists(state.tempSessionFilePath))
		{
			m_sceneOps.newScene();
			SceneSerializer::load(*this, state.tempSessionFilePath, nullptr, true, nullptr, &newToSaved, false);
			ShapeBindingSystem::update(*m_context.registry);
			m_sceneOps.syncAllConstraintsClusterMembership();
		}
		std::unordered_map<Entity, Entity> savedToNew;
		savedToNew.reserve(newToSaved.size());
		for (const auto& [newEnt, savedEnt] : newToSaved)
		{
			savedToNew[savedEnt] = newEnt;
		}

		m_context.currentScenePath = state.currentScenePath;
		m_context.isSceneDirty = state.isSceneDirty;
		m_context.gridEnabled = state.gridEnabled;
		m_context.gridSnap = state.gridSnap;
		m_context.gridSize = state.gridSize;
		m_context.playGravity = state.playGravity;
		m_context.playDamping = state.playDamping;
		m_context.selectIndividualClusterEntities = state.selectIndividualClusterEntities;
		m_context.clusterAssetWriteTimes = state.clusterAssetWriteTimes;

		Entity camEntity = m_context.services->render().getCameraEntity();
		if (m_context.registry->hasComponent<Transform>(camEntity))
		{
			auto& cam = m_context.registry->getComponent<Transform>(camEntity);
			cam.position = state.cameraPosition;
			m_context.registry->setComponentDirty(cam);
		}

		m_context.groups.clear();
		m_context.nextGroupId = 1;
		for (const auto& sg : state.savedGroups)
		{
			EditorGroup g;
			g.id = sg.id;
			g.name = sg.name;
			for (uint32_t cId : sg.clusterIds)
			{
				if (m_context.services->clusters().getById(cId) != nullptr &&
					std::find(g.clusterIds.begin(), g.clusterIds.end(), cId) == g.clusterIds.end())
				{
					g.clusterIds.push_back(cId);
				}
			}
			for (uint32_t eid : sg.entityIds)
			{
				auto it = savedToNew.find(static_cast<Entity>(eid));
				if (it == savedToNew.end() || !m_context.registry->isEntityAlive(it->second))
				{
					continue;
				}
				Entity mappedEnt = it->second;
				if (std::find(g.entities.begin(), g.entities.end(), mappedEnt) == g.entities.end())
				{
					g.entities.push_back(mappedEnt);
				}
			}
			m_context.nextGroupId = std::max(m_context.nextGroupId, g.id + 1);
			m_context.groups.push_back(std::move(g));
		}

		// Auto-reload any cluster assets modified while editing in Cluster Editor
		const bool wasDirty = m_context.isSceneDirty;
		m_toolsMgr.pollAssetModifications();
		m_context.isSceneDirty = wasDirty;
		m_sceneOps.refreshMissingAssets(true);
	}

	void SceneEditor::onCustomUI(Registry& registry, ServiceProvider& services)
	{
		m_context.scene = this;
		m_context.registry = &registry;
		m_context.services = &services;
		m_context.simulation2D = &m_simulation2D;
		m_context.worldRenderContext = &m_2DWorldRenderContext;
		m_context.uiRenderContext = &m_UIRenderContext;

		m_menuBar.renderMenuBar(m_context, m_sceneOps, m_toolsMgr, m_viewport);
		renderLeftPanel();
		m_inspector.renderInspector(m_context, m_sceneOps, m_toolsMgr);
		m_viewport.renderBottomToolbar(m_context, m_sceneOps);
		m_viewport.renderViewportDropTarget(m_context, m_sceneOps);
		m_background.renderShaderEditorWindow(m_context);
		m_viewport.renderProjectModal(m_context, m_sceneOps);
		renderConvertGroupModal();
		renderMissingAssetsModal();
		m_contentBrowser.renderModals(m_context, m_sceneOps, m_toolsMgr);
		m_viewport.renderViewportContextMenu(m_context, m_sceneOps);
		m_viewport.handleCustomUIShortcuts(m_context, m_sceneOps);
		m_viewport.renderViewportOverlays(m_context, m_sceneOps);
		m_sceneOps.syncUndoStateAfterUI();
		m_sceneOps.renderUnsavedChangesModal();
		Tools::ToolsSession::updateProjectRunnerUI(!m_context.unsavedPrompt.isOpenOrPending(),
												   [this](std::function<void()> proceed)
												   { m_sceneOps.saveBeforeProceed(std::move(proceed)); });
	}

	void SceneEditor::renderConvertGroupModal()
	{
		if (m_context.openConvertGroupToClusterModal)
		{
			ImGui::OpenPopup("Convert Group to Cluster");
			m_context.openConvertGroupToClusterModal = false;
		}
		if (ImGui::BeginPopupModal("Convert Group to Cluster", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			const auto* g = m_sceneOps.findGroup(m_context.convertGroupTargetId);
			if (!g)
			{
				ImGui::CloseCurrentPopup();
				ImGui::EndPopup();
				return;
			}

			ImGui::Text("Group \"%s\" (%zu entities, %zu clusters)", g->name.c_str(), g->entities.size(),
						g->clusterIds.size());
			ImGui::Separator();
			ImGui::Text("Cluster asset name:");
			const bool enterPressed =
				ImGui::InputText("##ConvertGroupClusterName", m_context.convertGroupClusterNameBuf,
								 sizeof(m_context.convertGroupClusterNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);

			const std::filesystem::path previewPath =
				m_sceneOps.resolveUniqueClusterAssetPath(m_context.convertGroupClusterNameBuf);
			ImGui::TextDisabled("Will save as: %s", previewPath.filename().string().c_str());

			ImGui::Spacing();
			ImGui::Checkbox("Replace group in scene with cluster", &m_context.convertGroupReplaceInScene);
			ImGui::Checkbox("Open in Cluster Editor", &m_context.convertGroupOpenInEditor);

			ImGui::Spacing();
			const bool canConvert = !m_context.isSimulating && m_sceneOps.canConvertGroupToCluster(g->id);
			if (!canConvert)
			{
				ImGui::BeginDisabled();
			}
			const bool clickedConvert = ImGui::Button("Convert", ImVec2(120.0f, 0.0f));
			if (!canConvert)
			{
				ImGui::EndDisabled();
			}
			if (canConvert && (clickedConvert || enterPressed))
			{
				const std::filesystem::path created = m_sceneOps.convertGroupToCluster(
					m_context.convertGroupTargetId, m_context.convertGroupClusterNameBuf,
					m_context.convertGroupReplaceInScene);
				ImGui::CloseCurrentPopup();
				if (!created.empty() && m_context.convertGroupOpenInEditor)
				{
					m_toolsMgr.launchClusterEditor(created.string());
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}

	void SceneEditor::renderMissingAssetsModal()
	{
		if (m_context.openMissingAssetsModal)
		{
			ImGui::OpenPopup("Fix Missing Assets");
			m_context.openMissingAssetsModal = false;
		}

		ImGui::SetNextWindowSize(ImVec2(760.0f, 420.0f), ImGuiCond_Appearing);
		if (ImGui::BeginPopupModal("Fix Missing Assets", nullptr, ImGuiWindowFlags_NoCollapse))
		{
			const size_t missingCount = m_context.missingAssets.size();
			if (missingCount == 0)
			{
				ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), "All scene asset references are valid.");
			}
			else
			{
				ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "%zu missing asset reference(s) found.",
								   missingCount);
			}

			const float rescanW = 90.0f;
			ImGui::SameLine((std::max)(ImGui::GetCursorPosX() + 8.0f, ImGui::GetWindowContentRegionMax().x - rescanW));
			if (ImGui::Button("Rescan", ImVec2(rescanW, 0.0f)))
			{
				m_context.project.scanAssets();
				m_sceneOps.refreshMissingAssets(true);
			}

			ImGui::Separator();

			if (!m_context.missingAssets.empty())
			{
				ImGui::Checkbox("Reload clusters after relinking", &m_context.relinkReloadClusters);
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Immediately reload affected cluster instances from the new file.\n"
									  "Scene overrides on matched entities are preserved.");
				}

				size_t readyCount = 0;
				for (const auto& entry : m_context.missingAssets)
				{
					if (!entry.selectedReplacementPath.empty())
					{
						++readyCount;
					}
				}

				if (readyCount > 0)
				{
					ImGui::SameLine(0.0f, 16.0f);
					if (m_context.isSimulating)
					{
						ImGui::BeginDisabled();
					}
					const std::string relinkAllLabel = "Relink All Selected (" + std::to_string(readyCount) + ")";
					if (ImGui::Button(relinkAllLabel.c_str()))
					{
						m_sceneOps.relinkAllSuggestedMissingAssets(m_context.relinkReloadClusters);
					}
					if (m_context.isSimulating)
					{
						ImGui::EndDisabled();
					}
				}

				if (m_context.isSimulating)
				{
					ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "Stop simulation to relink or unlink assets.");
				}

				ImGui::Spacing();

				const std::string assetsRootNorm =
					m_context.project.isOpen() ? m_context.project.getAssetsPath().generic_string() : std::string();

				auto formatCandidateLabel = [&](const std::string& fullPath) -> std::string
				{
					if (fullPath.empty())
					{
						return "<Select replacement...>";
					}
					std::error_code ec;
					if (!assetsRootNorm.empty())
					{
						std::filesystem::path rel =
							std::filesystem::relative(fullPath, m_context.project.getAssetsPath(), ec);
						if (!ec && !rel.empty() && *rel.begin() != "..")
						{
							return rel.generic_string();
						}
					}
					return std::filesystem::path(fullPath).filename().string();
				};

				ImGui::BeginChild("##MissingAssetsList", ImVec2(0.0f, -38.0f), true);
				for (size_t i = 0; i < m_context.missingAssets.size(); ++i)
				{
					auto& entry = m_context.missingAssets[i];
					ImGui::PushID(static_cast<int>(i));

					if (entry.kind == MissingAssetKind::Cluster)
					{
						ImGui::TextColored(ImVec4(0.35f, 0.8f, 1.0f, 1.0f), "[Cluster]");
					}
					else
					{
						ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.55f, 1.0f), "[Shape]");
					}
					ImGui::SameLine();
					ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "%s", entry.assetPath.c_str());

					std::string summary;
					if (entry.kind == MissingAssetKind::Cluster)
					{
						const size_t n = entry.affectedClusterIds.size();
						summary = "(" + std::to_string(n) + (n == 1 ? " cluster" : " clusters");
						if (n == 1 && !entry.affectedLabels.empty())
						{
							summary += ": " + entry.affectedLabels[0];
						}
						summary += ")";
					}
					else
					{
						const size_t n = entry.affectedEntities.size();
						summary = "(" + std::to_string(n) + (n == 1 ? " entity" : " entities");
						if (n == 1 && !entry.affectedLabels.empty())
						{
							summary += ": " + entry.affectedLabels[0];
						}
						summary += ")";
					}
					ImGui::SameLine();
					ImGui::TextDisabled("%s", summary.c_str());
					if (ImGui::IsItemHovered() && ImGui::BeginTooltip())
					{
						ImGui::TextUnformatted(entry.assetPath.c_str());
						if (!entry.affectedLabels.empty())
						{
							ImGui::Separator();
							for (const auto& lbl : entry.affectedLabels)
							{
								ImGui::BulletText("%s", lbl.c_str());
							}
						}
						ImGui::EndTooltip();
					}

					const float avail = ImGui::GetContentRegionAvail().x;
					const float browseW = 74.0f;
					const float relinkW = 64.0f;
					const float unlinkW = (entry.kind == MissingAssetKind::Cluster) ? 64.0f : 82.0f;
					const float spacing = ImGui::GetStyle().ItemSpacing.x;
					const float comboW = (std::max)(140.0f, avail - (browseW + relinkW + unlinkW + spacing * 3.0f));

					std::string preview = formatCandidateLabel(entry.selectedReplacementPath);
					if (entry.isAutoSuggested && !entry.selectedReplacementPath.empty())
					{
						preview += " (suggested)";
					}

					ImGui::SetNextItemWidth(comboW);
					if (ImGui::BeginCombo("##ReplacementCombo", preview.c_str()))
					{
						const auto& candidates = (entry.kind == MissingAssetKind::Cluster)
													 ? m_context.project.getClusters()
													 : m_context.project.getCustomShapes();
						if (candidates.empty())
						{
							ImGui::TextDisabled("No matching assets in project");
						}
						else
						{
							for (const auto& cand : candidates)
							{
								const std::string candFull = cand.fullPath.string();
								const std::string candLabel =
									!cand.relativePath.empty() ? cand.relativePath : cand.fileName;
								const bool isSelected = (entry.selectedReplacementPath == candFull);
								if (ImGui::Selectable(candLabel.c_str(), isSelected))
								{
									entry.selectedReplacementPath = candFull;
									entry.isAutoSuggested = false;
								}
								if (isSelected)
								{
									ImGui::SetItemDefaultFocus();
								}
							}
						}
						ImGui::EndCombo();
					}

					ImGui::SameLine();
					if (ImGui::Button("Browse...", ImVec2(browseW, 0.0f)))
					{
						m_sceneOps.openBrowseMissingAssetDialog(entry.kind, entry.assetPath);
					}

					ImGui::SameLine();
					const bool canRelink = !m_context.isSimulating && !entry.selectedReplacementPath.empty();
					if (!canRelink)
					{
						ImGui::BeginDisabled();
					}
					const bool clickedRelink = ImGui::Button("Relink", ImVec2(relinkW, 0.0f));
					if (!canRelink)
					{
						ImGui::EndDisabled();
					}
					if (clickedRelink)
					{
						const MissingAssetKind kind = entry.kind;
						const std::string origPath = entry.assetPath;
						const std::string newPath = entry.selectedReplacementPath;
						m_sceneOps.relinkMissingAsset(kind, origPath, newPath, m_context.relinkReloadClusters);
						ImGui::PopID();
						break;
					}

					ImGui::SameLine();
					if (m_context.isSimulating)
					{
						ImGui::BeginDisabled();
					}
					const char* unlinkLabel = (entry.kind == MissingAssetKind::Cluster) ? "Unlink" : "Use Circle";
					const bool clickedUnlink = ImGui::Button(unlinkLabel, ImVec2(unlinkW, 0.0f));
					if (m_context.isSimulating)
					{
						ImGui::EndDisabled();
					}
					if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					{
						if (entry.kind == MissingAssetKind::Cluster)
						{
							ImGui::SetTooltip("Keep cluster entities in scene without an external file link");
						}
						else
						{
							ImGui::SetTooltip("Fallback to built-in Circle and clear missing warning");
						}
					}
					if (clickedUnlink)
					{
						const MissingAssetKind kind = entry.kind;
						const std::string origPath = entry.assetPath;
						m_sceneOps.unlinkMissingAsset(kind, origPath);
						ImGui::PopID();
						break;
					}

					ImGui::Spacing();
					ImGui::Separator();
					ImGui::Spacing();
					ImGui::PopID();
				}
				ImGui::EndChild();
			}

			ImGui::Spacing();
			if (m_context.isSceneDirty)
			{
				ImGui::TextDisabled("Save scene (Ctrl+S) to keep updated asset paths.");
				ImGui::SameLine();
			}
			const float closeW = 90.0f;
			ImGui::SameLine((std::max)(ImGui::GetCursorPosX() + 8.0f, ImGui::GetWindowContentRegionMax().x - closeW));
			if (ImGui::Button("Close", ImVec2(closeW, 0.0f)))
			{
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}
	}

	void SceneEditor::renderLeftPanel()
	{
		const float winH = ImGui::GetIO().DisplaySize.y;
		const float panelH = winH - m_context.menuBarHeight;

		ImGui::SetNextWindowPos(ImVec2(0.0f, m_context.menuBarHeight), ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(EditorContext::LEFT_PANEL_WIDTH, panelH), ImGuiCond_Always);

		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
									   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
									   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
									   ImGuiWindowFlags_NoScrollWithMouse;

		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.12f, 0.13f, 1.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

		if (ImGui::Begin("##LeftPanel", nullptr, flags))
		{
			const float availH = ImGui::GetContentRegionAvail().y;
			const float topH = (std::max)(80.0f, availH * 0.5f - 6.0f);

			if (ImGui::BeginChild("##LeftHierarchyHalf", ImVec2(0.0f, topH), false))
			{
				if (ImGui::BeginTabBar("##LeftTopTabs"))
				{
					if (ImGui::BeginTabItem("Hierarchy"))
					{
						m_hierarchy.renderHierarchyTab(m_context, m_sceneOps, m_toolsMgr);
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Scenes"))
					{
						m_contentBrowser.renderScenesTab(m_context, m_sceneOps);
						ImGui::EndTabItem();
					}
					ImGui::EndTabBar();
				}
			}
			ImGui::EndChild();

			ImGui::Separator();

			if (ImGui::BeginChild("##LeftBottomTabsHalf", ImVec2(0.0f, 0.0f), false))
			{
				if (ImGui::BeginTabBar("##LeftBottomTabs"))
				{
					if (ImGui::BeginTabItem("Assets"))
					{
						m_contentBrowser.renderAssetBrowserTab(m_context, m_sceneOps, m_toolsMgr);
						ImGui::EndTabItem();
					}
					ImGuiTabItemFlags matTabFlags = 0;
					if (m_context.selectMaterialsTab)
					{
						matTabFlags |= ImGuiTabItemFlags_SetSelected;
						m_context.selectMaterialsTab = false;
					}
					if (ImGui::BeginTabItem("Materials", nullptr, matTabFlags))
					{
						m_materials.renderMaterialsTab(m_context);
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Background"))
					{
						m_background.renderBackgroundTab(m_context);
						ImGui::EndTabItem();
					}
					if (ImGui::BeginTabItem("Lighting"))
					{
						m_lighting.renderLightingTab(m_context, m_sceneOps);
						ImGui::EndTabItem();
					}
					ImGui::EndTabBar();
				}
			}
			ImGui::EndChild();
		}
		ImGui::End();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
	}
} // namespace WeirdEngine

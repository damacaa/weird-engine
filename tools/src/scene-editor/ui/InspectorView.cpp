#include "scene-editor/ui/InspectorView.h"
#include "scene-editor/services/ExternalToolsManager.h"
#include "scene-editor/services/SceneOperations.h"
#include "scene-editor/ui/LightingEditorView.h"
#include "scene-editor/ui/MaterialEditorView.h"
#include "shared/ShapeBindingInspectorWidget.h"
#include "shared/ShapeEditorUtils.h"
#include "shared/ShapeInspectorWidget.h"

#include "ToolsSession.h"
#include "weird-audio/SdfSong.h"
#include "weird-engine.h"
#include "weird-engine/components/FlyMovement.h"
#include "weird-engine/components/FlyMovement2D.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/math/Default3DSDFs.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-physics/components/DistanceConstraint.h"
#include "weird-physics/components/RigidBody.h"
#include "weird-physics/components/Spring.h"
#include "weird-renderer/components/Button.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/components/SDFRenderer.h"
#include "weird-renderer/components/Shape.h"
#include "weird-renderer/components/TextRenderer.h"
#include "weird-renderer/scene/Light.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <imgui.h>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace WeirdEngine::Tools::SceneEd
{
	void InspectorView::renderInspector(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr)
	{
		const float winW = ImGui::GetIO().DisplaySize.x;
		const float winH = ImGui::GetIO().DisplaySize.y;
		const float panelH = winH - ctx.menuBarHeight; // Full height to window bottom!

		ImGui::SetNextWindowPos(ImVec2(winW - EditorContext::RIGHT_PANEL_WIDTH, ctx.menuBarHeight), ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(EditorContext::RIGHT_PANEL_WIDTH, panelH), ImGuiCond_Always);

		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
									   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
									   ImGuiWindowFlags_NoCollapse;

		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.12f, 0.13f, 1.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

		if (ImGui::Begin("##InspectorPanel", nullptr, flags))
		{
			ImGui::TextDisabled("INSPECTOR");
			ImGui::Separator();

			if (ctx.selectedGroupId != 0)
			{
				renderGroupInspector(ctx, sceneOps);
			}
			else if (ctx.selectedEntities.size() + ctx.selectedClusterIds.size() > 1)
			{
				renderMultiSelectionInspector(ctx, sceneOps);
			}
			else if (ctx.selectedClusterId != 0)
			{
				renderClusterInspector(ctx, sceneOps, toolsMgr);
			}
			else if (ctx.selectedEntity != INVALID_ENTITY)
			{
				renderEntityInspector(ctx, sceneOps, toolsMgr);
			}
			else if (ctx.hasSelectedAsset())
			{
				renderAssetInspector(ctx, sceneOps, toolsMgr);
			}
			else
			{
				ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "No entity, cluster, or asset selected.");
				ImGui::Spacing();
				ImGui::TextWrapped("Click an object in the viewport/hierarchy, or an asset in the Assets tab.");
			}
		}
		ImGui::End();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
	}

	void InspectorView::releaseResources()
	{
		m_assetPreview.release();
	}

	void InspectorView::renderAssetInspector(EditorContext& ctx, SceneOperations& sceneOps,
											 ExternalToolsManager& toolsMgr)
	{
		std::error_code ec;
		if (ctx.selectedAssetPath.empty() || !std::filesystem::is_regular_file(ctx.selectedAssetPath, ec) || ec)
		{
			ctx.clearSelectedAsset();
			return;
		}

		const bool isCluster = (ctx.selectedAssetType == AssetInfo::Type::Cluster);
		const std::string fullPathStr = ctx.selectedAssetPath.string();
		const std::string stem = ctx.selectedAssetPath.stem().string();
		const std::string relPath = ctx.project.isOpen() ? ctx.project.getRelativeAssetPath(fullPathStr)
														 : ctx.selectedAssetPath.filename().string();

		if (isCluster)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.32f, 1.0f), "Cluster Asset");
		}
		else
		{
			ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.55f, 1.0f), "Custom Shape Asset");
		}
		ImGui::TextUnformatted(stem.c_str());
		ImGui::TextDisabled("%s", relPath.c_str());
		ImGui::Separator();
		ImGui::Spacing();

		m_assetPreview.ensurePreview(ctx.selectedAssetPath, ctx.selectedAssetType, ctx);
		const float displaySize = (std::min)(280.0f, (std::max)(120.0f, ImGui::GetContentRegionAvail().x));
		if (m_assetPreview.hasValidPreview())
		{
			m_assetPreview.drawPreviewWidget(displaySize, m_showClusterPreviewOverlay);
		}
		else
		{
			ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.35f, 1.0f), "Preview unavailable");
			if (!m_assetPreview.getErrorMessage().empty())
			{
				ImGui::TextWrapped("%s", m_assetPreview.getErrorMessage().c_str());
			}
		}

		if (isCluster)
		{
			ImGui::Checkbox("Show Links & Pins", &m_showClusterPreviewOverlay);
		}

		ImGui::Spacing();

		// Huge primary Edit button
		if (isCluster)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.46f, 0.14f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.56f, 0.20f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.64f, 0.38f, 0.10f, 1.0f));
			if (ImGui::Button("Edit in Cluster Editor", ImVec2(-1.0f, 44.0f)))
			{
				toolsMgr.launchClusterEditor(fullPathStr);
			}
			ImGui::PopStyleColor(3);
		}
		else
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.58f, 0.38f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.68f, 0.45f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.48f, 0.31f, 1.0f));
			if (ImGui::Button("Edit in Shape Editor", ImVec2(-1.0f, 44.0f)))
			{
				toolsMgr.launchShapeEditor(fullPathStr);
			}
			ImGui::PopStyleColor(3);
		}

		ImGui::Spacing();

		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float halfW = (std::max)(60.0f, (ImGui::GetContentRegionAvail().x - spacing) * 0.5f);
		if (isCluster)
		{
			if (ImGui::Button("Spawn in Scene", ImVec2(halfW, 26.0f)))
			{
				sceneOps.spawnCluster(fullPathStr, sceneOps.getCameraCenterWorld());
			}
			ImGui::SameLine();
			if (ImGui::Button("Reload in Scene", ImVec2(halfW, 26.0f)))
			{
				sceneOps.reloadClustersFromAsset(fullPathStr);
			}
		}
		else
		{
			if (ImGui::Button("Add to Scene", ImVec2(halfW, 26.0f)))
			{
				sceneOps.spawnCustomShape(fullPathStr, sceneOps.getCameraCenterWorld());
			}
			ImGui::SameLine();
			if (ImGui::Button("Reload in Scene", ImVec2(halfW, 26.0f)))
			{
				sceneOps.reloadCustomShape(fullPathStr);
			}

			ImGui::Spacing();
			const std::string assetNorm = ToolsSession::normalizePath(fullPathStr);
			auto& music = ctx.services->audio().music();
			const bool isThisSongPlaying =
				(music.isPlaying() && music.getCurrentSong() != nullptr && m_activeSongAssetNorm == assetNorm);
			if (isThisSongPlaying)
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.24f, 0.24f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.84f, 0.30f, 0.30f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.18f, 0.18f, 1.0f));
				if (ImGui::Button("Stop Song", ImVec2(-1.0f, 28.0f)))
				{
					music.setPlaying(false);
				}
				ImGui::PopStyleColor(3);
			}
			else
			{
				const bool hasSongExpr = (m_assetPreview.getCompiledShapeExpr().node != nullptr);
				if (!hasSongExpr)
				{
					ImGui::BeginDisabled();
				}
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.36f, 0.28f, 0.68f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.44f, 0.35f, 0.80f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.28f, 0.21f, 0.56f, 1.0f));
				if (ImGui::Button("Play as Current Song", ImVec2(-1.0f, 28.0f)))
				{
					auto song =
						WeirdAudio::SdfSong::create(stem, m_assetPreview.getCompiledShapeExpr(), glm::vec2(0.0f));
					const auto& params = m_assetPreview.getDefaultParams();
					for (size_t i = 0; i < 8; ++i)
					{
						song->setParameter(i, params[i]);
					}
					song->calculateMusicalPropertiesFromShape();
					ctx.services->audio().setSong(song, false);
					music.resetInstrumentRackToShape();
					music.setPlaying(true);
					m_activeSongAssetNorm = assetNorm;
				}
				ImGui::PopStyleColor(3);
				if (!hasSongExpr)
				{
					ImGui::EndDisabled();
				}
			}
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip("Set this custom shape as the engine's current SDF song and play it.");
			}
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::TextDisabled("INFO");

		if (m_assetPreview.hasBounds())
		{
			const glm::vec2 sz = m_assetPreview.getBoundsSize();
			ImGui::Text("Bounds: %.2f x %.2f", sz.x, sz.y);
		}

		if (isCluster)
		{
			ImGui::Text("Dots: %zu (%zu fixed)", m_assetPreview.getDotCount(), m_assetPreview.getFixedDotCount());
			ImGui::Text("Shapes: %zu", m_assetPreview.getShapeCount());
			ImGui::Text("Links: %zu springs, %zu constraints", m_assetPreview.getSpringCount(),
						m_assetPreview.getConstraintCount());
		}
		else
		{
			ImGui::Text("Graph Nodes: %zu", m_assetPreview.getNodeCount());
			const auto& params = m_assetPreview.getDefaultParams();
			const auto& names = m_assetPreview.getParamNames();
			bool anyNamedOrNonZero = false;
			for (int i = 0; i < 8; ++i)
			{
				if (!names[i].empty() || std::abs(params[i]) > 1e-4f)
				{
					anyNamedOrNonZero = true;
					break;
				}
			}
			if (anyNamedOrNonZero && ImGui::CollapsingHeader("Default Parameters", ImGuiTreeNodeFlags_DefaultOpen))
			{
				for (int i = 0; i < 8; ++i)
				{
					if (names[i].empty() && std::abs(params[i]) <= 1e-4f)
					{
						continue;
					}
					const std::string label = names[i].empty() ? ("var" + std::to_string(i)) : names[i];
					ImGui::TextDisabled("%s: %.2f", label.c_str(), params[i]);
				}
			}
		}
	}

	void InspectorView::renderGroupInspector(EditorContext& ctx, SceneOperations& sceneOps)
	{
		auto* g = ctx.findGroup(ctx.selectedGroupId);
		if (!g)
		{
			ctx.selectedGroupId = 0;
			return;
		}

		ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Group (Dummy Container)");
		ImGui::TextDisabled("ID: %u | %zu Entities, %zu Clusters", g->id, g->entities.size(), g->clusterIds.size());
		ImGui::Separator();

		char nameBuf[128];
		std::snprintf(nameBuf, sizeof(nameBuf), "%s", g->name.c_str());
		if (ImGui::InputText("Group Name", nameBuf, sizeof(nameBuf)))
		{
			g->name = nameBuf;
			ctx.isSceneDirty = true;
		}

		ImGui::Spacing();
		const bool canConvert = !ctx.isSimulating && sceneOps.canConvertGroupToCluster(g->id);
		if (!canConvert)
		{
			ImGui::BeginDisabled();
		}
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.50f, 0.62f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.58f, 0.72f, 1.0f));
		if (ImGui::Button("Convert to Cluster...", ImVec2(-1.0f, 26.0f)))
		{
			sceneOps.requestConvertGroupToCluster(g->id);
		}
		ImGui::PopStyleColor(2);
		if (!canConvert)
		{
			ImGui::EndDisabled();
		}
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				ctx.isSimulating
					? "Stop simulation to convert this group into a cluster asset."
					: (canConvert ? "Save this group as a reusable .weirdcluster asset and replace it in the scene."
								  : "Group must contain at least one entity or cluster."));
		}

		if (ImGui::Button("Ungroup (Ctrl+Shift+G)", ImVec2(-1.0f, 26.0f)))
		{
			sceneOps.ungroupSelected();
			return;
		}

		if (sceneOps.canGroupSelected())
		{
			if (ImGui::Button("Add Selected Items to This Group", ImVec2(-1.0f, 24.0f)))
			{
				for (Entity e : ctx.selectedEntities)
					sceneOps.addEntityToGroup(g->id, e);
				for (uint32_t cId : ctx.selectedClusterIds)
					sceneOps.addClusterToGroup(g->id, cId);
			}
		}

		ImGui::Separator();
		ImGui::Text("Contents (%zu items):", g->clusterIds.size() + g->entities.size());

		for (size_t i = 0; i < g->clusterIds.size();)
		{
			uint32_t cId = g->clusterIds[i];
			auto* c = ctx.services->clusters().getById(cId);
			std::string label = c ? ("[Cluster] " + c->name) : ("Cluster #" + std::to_string(cId));
			ImGui::BulletText("%s", label.c_str());
			ImGui::SameLine(ImGui::GetContentRegionAvail().x - 60.0f);
			ImGui::PushID(static_cast<int>(1000 + cId));
			if (ImGui::SmallButton("Remove"))
			{
				g->clusterIds.erase(g->clusterIds.begin() + i);
				ctx.isSceneDirty = true;
			}
			else
			{
				++i;
			}
			ImGui::PopID();
		}

		for (size_t i = 0; i < g->entities.size();)
		{
			Entity e = g->entities[i];
			std::string label = sceneOps.formatEntityLabel(e);
			ImGui::BulletText("%s", label.c_str());
			ImGui::SameLine(ImGui::GetContentRegionAvail().x - 60.0f);
			ImGui::PushID(static_cast<int>(2000 + e));
			if (ImGui::SmallButton("Remove"))
			{
				g->entities.erase(g->entities.begin() + i);
				ctx.isSceneDirty = true;
			}
			else
			{
				++i;
			}
			ImGui::PopID();
		}

		ImGui::Spacing();
		ImGui::Separator();
		if (ImGui::Button("Delete Group", ImVec2(-1.0f, 24.0f)))
		{
			sceneOps.ungroupSelected();
		}
	}

	void InspectorView::renderMultiSelectionInspector(EditorContext& ctx, SceneOperations& sceneOps)
	{
		ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Multi-Selection");
		ImGui::TextDisabled("%zu Entities, %zu Clusters selected", ctx.selectedEntities.size(),
							ctx.selectedClusterIds.size());
		ImGui::Separator();

		if (ImGui::Button("Group Selected (Ctrl+G)", ImVec2(-1.0f, 26.0f)))
		{
			sceneOps.groupSelected();
			return;
		}

		// Batch Layer Assignment for selected shapes (including shapes inside selected clusters)
		std::vector<Entity> selectedShapes;
		std::unordered_set<Entity> seenShapeEntities;
		auto collectShapeEntity = [&](Entity e)
		{
			if (ctx.registry->isEntityAlive(e) && ctx.registry->hasComponent<Shape>(e) &&
				seenShapeEntities.insert(e).second)
			{
				selectedShapes.push_back(e);
			}
		};
		for (Entity e : ctx.selectedEntities)
		{
			collectShapeEntity(e);
		}
		for (uint32_t cId : ctx.selectedClusterIds)
		{
			if (const auto* cluster = ctx.services->clusters().getById(cId))
			{
				for (Entity member : cluster->entities)
				{
					collectShapeEntity(member);
				}
			}
		}
		if (!selectedShapes.empty())
		{
			ImGui::Spacing();
			ImGui::Text("Shape Layer (%zu shapes):", selectedShapes.size());
			ImGui::SetNextItemWidth(110.0f);
			if (ImGui::InputInt("##MultiShapeLayer", &ctx.multiSelectShapeLayer, 1, 1))
			{
				ctx.multiSelectShapeLayer =
					std::clamp(ctx.multiSelectShapeLayer, 0, static_cast<int>(Shape::GLOBAL_LAYER) - 1);
			}
			ImGui::SameLine();
			if (ImGui::Button("Set Layer"))
			{
				ctx.multiSelectShapeLayer =
					std::clamp(ctx.multiSelectShapeLayer, 0, static_cast<int>(Shape::GLOBAL_LAYER) - 1);
				for (Entity se : selectedShapes)
				{
					sceneOps.setShapeLayer(se, static_cast<uint16_t>(ctx.multiSelectShapeLayer));
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Global"))
			{
				for (Entity se : selectedShapes)
				{
					sceneOps.setShapeLayer(se, Shape::GLOBAL_LAYER);
				}
			}
		}

		if (ctx.selectedEntities.size() == 2 && ctx.selectedClusterIds.empty())
		{
			if (ImGui::Button("Create Spring Between Pair", ImVec2(-1.0f, 24.0f)))
			{
				auto it = ctx.selectedEntities.begin();
				Entity entA = *it++;
				Entity entB = *it;
				Entity springEnt = ctx.registry->createEntity();
				ctx.services->names().setName(springEnt, "Spring_" + std::to_string(entA) + "_" + std::to_string(entB));
				auto& sp = ctx.registry->addComponent<Spring>(springEnt);
				sp.entityA = entA;
				sp.entityB = entB;
				vec2 posA = sceneOps.getEntityPosition(entA);
				vec2 posB = sceneOps.getEntityPosition(entB);
				sp.restDistance = glm::distance(posA, posB);
				sp.stiffness = 1.0f;
				ctx.registry->setComponentDirty(sp);
				sceneOps.syncConstraintClusterMembership(springEnt, entA, entB);
				sceneOps.selectEntity(springEnt, false);
				ctx.isSceneDirty = true;
				return;
			}
			if (ImGui::Button("Create Distance Constraint Between Pair", ImVec2(-1.0f, 24.0f)))
			{
				auto it = ctx.selectedEntities.begin();
				Entity entA = *it++;
				Entity entB = *it;
				Entity dcEnt = ctx.registry->createEntity();
				ctx.services->names().setName(dcEnt, "DistanceConstraint_" + std::to_string(entA) + "_" +
														 std::to_string(entB));
				auto& dc = ctx.registry->addComponent<DistanceConstraint>(dcEnt);
				dc.entityA = entA;
				dc.entityB = entB;
				vec2 posA = sceneOps.getEntityPosition(entA);
				vec2 posB = sceneOps.getEntityPosition(entB);
				dc.distance = glm::distance(posA, posB);
				ctx.registry->setComponentDirty(dc);
				sceneOps.syncConstraintClusterMembership(dcEnt, entA, entB);
				sceneOps.selectEntity(dcEnt, false);
				ctx.isSceneDirty = true;
				return;
			}
		}

		float avail = ImGui::GetContentRegionAvail().x;
		float thirdW = (avail - 8.0f) / 3.0f;
		if (ImGui::Button("Copy", ImVec2(thirdW, 22.0f)))
		{
			sceneOps.copySelected();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cut", ImVec2(thirdW, 22.0f)))
		{
			sceneOps.cutSelected();
			return;
		}
		ImGui::SameLine();
		if (ImGui::Button("Duplicate", ImVec2(thirdW, 22.0f)))
		{
			sceneOps.duplicateSelected();
			return;
		}

		if (ImGui::Button("Delete Selected (Del)", ImVec2(-1.0f, 24.0f)))
		{
			sceneOps.deleteSelected();
			return;
		}

		if (ImGui::Button("Deselect All (Esc)", ImVec2(-1.0f, 22.0f)))
		{
			sceneOps.deselectAll();
			return;
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Text("Selected Items:");

		for (uint32_t cId : ctx.selectedClusterIds)
		{
			auto* c = ctx.services->clusters().getById(cId);
			std::string label = c ? ("[Cluster] " + c->name) : ("Cluster #" + std::to_string(cId));
			ImGui::BulletText("%s", label.c_str());
		}

		for (Entity e : ctx.selectedEntities)
		{
			std::string label = sceneOps.formatEntityLabel(e);
			ImGui::BulletText("%s", label.c_str());
		}
	}

	void InspectorView::renderClusterInspector(EditorContext& ctx, SceneOperations& sceneOps,
											   ExternalToolsManager& toolsMgr)
	{
		auto* cluster = ctx.services->clusters().getById(ctx.selectedClusterId);
		if (!cluster)
		{
			ctx.selectedClusterIds.erase(ctx.selectedClusterId);
			ctx.selectedClusterId = ctx.selectedClusterIds.empty() ? 0 : *ctx.selectedClusterIds.begin();
			return;
		}

		ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Cluster Instance");
		ImGui::TextDisabled("ID: %u | Type: %s", cluster->id, cluster->type.c_str());
		if (!cluster->assetPath.empty())
		{
			const bool assetMissing = sceneOps.isClusterAssetMissing(cluster->id);
			if (assetMissing)
			{
				ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.2f, 1.0f), "Asset: %s (MISSING)",
								   std::filesystem::path(cluster->assetPath).filename().string().c_str());
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", cluster->assetPath.c_str());
				}
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.42f, 0.08f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.52f, 0.14f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.62f, 0.34f, 0.06f, 1.0f));
				if (ImGui::Button("Fix Missing Asset...", ImVec2(-1.0f, 24.0f)))
				{
					sceneOps.requestOpenMissingAssetsModal();
				}
				ImGui::PopStyleColor(3);
			}
			else
			{
				ImGui::TextDisabled("Asset: %s", std::filesystem::path(cluster->assetPath).filename().string().c_str());
				float avail = ImGui::GetContentRegionAvail().x;
				if (ImGui::Button("Edit in Cluster Editor", ImVec2(avail * 0.58f - 4.0f, 22.0f)))
				{
					toolsMgr.launchClusterEditor(cluster->assetPath);
				}
				ImGui::SameLine();
				if (ImGui::Button("Reload from File", ImVec2(-1.0f, 22.0f)))
				{
					sceneOps.reloadCluster(cluster->id);
				}
			}
		}
		ImGui::Separator();

		// Cluster Name (must remain unique across all clusters)
		if (ctx.clusterNameEditId != cluster->id)
		{
			std::snprintf(ctx.clusterNameBuf, sizeof(ctx.clusterNameBuf), "%s", cluster->name.c_str());
			ctx.clusterNameEditId = cluster->id;
			ctx.clusterNameConflict = false;
		}

		ImGui::InputText("Name", ctx.clusterNameBuf, sizeof(ctx.clusterNameBuf));
		const std::string draftName = ctx.clusterNameBuf;
		const bool isDuplicate = !draftName.empty() && [&]()
		{
			for (const auto& c : ctx.services->clusters().getAll())
			{
				if (c.id != cluster->id && c.name == draftName)
				{
					return true;
				}
			}
			return false;
		}();

		if (ImGui::IsItemEdited())
		{
			if (!draftName.empty() && !isDuplicate)
			{
				cluster->name = draftName;
				ctx.clusterNameConflict = false;
				ctx.isSceneDirty = true;
			}
			else
			{
				ctx.clusterNameConflict = true;
			}
		}
		else if (!ImGui::IsItemActive())
		{
			if (ctx.clusterNameConflict || draftName != cluster->name)
			{
				std::snprintf(ctx.clusterNameBuf, sizeof(ctx.clusterNameBuf), "%s", cluster->name.c_str());
				ctx.clusterNameConflict = false;
			}
		}

		if (ctx.clusterNameConflict)
		{
			if (draftName.empty())
			{
				ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Cluster name cannot be empty.");
			}
			else
			{
				ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Name '%s' is already in use.", draftName.c_str());
			}
		}

		// Reset Cluster Button
		ImGui::Spacing();
		if (ImGui::Button("Reset Shape at Current Centroid", ImVec2(-1.0f, 24.0f)))
		{
			sceneOps.resetClusterShapeAtCurrentCentroid(*cluster);
		}

		// Cluster Tags
		ImGui::Spacing();
		ImGui::Text("Tags:");
		for (size_t i = 0; i < cluster->tags.size();)
		{
			ImGui::PushID(static_cast<int>(i));
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.5f, 1.0f), "[%s]", cluster->tags[i].c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("x"))
			{
				cluster->tags.erase(cluster->tags.begin() + i);
				ctx.isSceneDirty = true;
			}
			else
			{
				ImGui::SameLine();
				++i;
			}
			ImGui::PopID();
		}

		ImGui::NewLine();
		ImGui::SetNextItemWidth(120.0f);
		ImGui::InputTextWithHint("##ClusterAddTag", "New tag...", ctx.newTagBuf, sizeof(ctx.newTagBuf));
		ImGui::SameLine();
		if (ImGui::Button("Add Tag") && ctx.newTagBuf[0] != '\0')
		{
			cluster->tags.push_back(ctx.newTagBuf);
			ctx.newTagBuf[0] = '\0';
			ctx.isSceneDirty = true;
		}

		ImGui::Separator();

		// Transform (Centroid position)
		float pos[2] = {cluster->position.x, cluster->position.y};
		if (ImGui::DragFloat2("Position", pos, 0.1f))
		{
			sceneOps.setSelectedPosition(vec2(pos[0], pos[1]));
			ctx.isSceneDirty = true;
		}

		// Cluster Materials
		ImGui::Spacing();
		if (ImGui::CollapsingHeader("Materials", ImGuiTreeNodeFlags_DefaultOpen))
		{
			// Ensure source material defaults are captured BEFORE any Quick Assign mutation
			const auto& restData = sceneOps.getOrCreateClusterRestData(*cluster);

			struct ClusterMaterialGroup
			{
				int count = 0;
				bool hasCurrent = false;
				bool isMixed = false;
				uint16_t currentMaterial = 0;
			};

			// Group member entities by their original asset (or pre-edit fallback) material slot
			std::map<uint16_t, ClusterMaterialGroup> materialGroups;
			bool anyMaterialModified = false;
			for (size_t idx = 0; idx < cluster->entities.size(); ++idx)
			{
				Entity e = cluster->entities[idx];
				const auto srcDef =
					MaterialEditorView::resolveClusterEntitySourceMaterials(*cluster, restData, e, idx, *ctx.registry);
				auto record = [&](uint16_t srcMat, uint16_t curMat, uint32_t overrideFlag)
				{
					auto& group = materialGroups[srcMat];
					group.count++;
					if (!group.hasCurrent)
					{
						group.hasCurrent = true;
						group.currentMaterial = curMat;
					}
					else if (group.currentMaterial != curMat)
					{
						group.isMixed = true;
					}
					if (curMat != srcMat ||
						(restData.hasAssetMaterialDefaults && (cluster->getOverrides(e) & overrideFlag) != 0))
					{
						anyMaterialModified = true;
					}
				};

				if (srcDef.hasShape)
				{
					record(srcDef.shapeMaterial, ctx.registry->getComponent<Shape>(e).material,
						   ClusterOverrideFlag::ShapeMaterial);
				}
				if (srcDef.hasDot)
				{
					record(srcDef.dotMaterial, static_cast<uint16_t>(ctx.registry->getComponent<Dot>(e).materialId),
						   ClusterOverrideFlag::DotMaterial);
				}
				if (srcDef.hasText)
				{
					record(srcDef.textMaterial, ctx.registry->getComponent<TextRenderer>(e).material,
						   ClusterOverrideFlag::TextMaterial);
				}
			}

			// 1. Quick Reassign All palette
			ImGui::Text("Quick Assign All Shapes:");
			const float swatchSize = 22.0f;
			const float spacing = 3.0f;
			for (int i = 0; i < 16; ++i)
			{
				if (i > 0 && i % 8 != 0)
				{
					ImGui::SameLine(0.0f, spacing);
				}
				ImGui::PushID(i);
				const auto& mat = ctx.services->materials2D().get(static_cast<uint16_t>(i));
				if (ImGui::ColorButton(
						"##ClusterAssignAllSwatch", ImVec4(mat.color.r, mat.color.g, mat.color.b, mat.color.a),
						ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(swatchSize, swatchSize)))
				{
					MaterialEditorView::setClusterAllMaterials(*cluster, static_cast<uint16_t>(i), ctx);
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Assign ALL entities in cluster to [%d] %s", i,
									  mat.name.empty() ? ("Material " + std::to_string(i)).c_str() : mat.name.c_str());
				}
				ImGui::PopID();
			}

			ImGui::Spacing();

			// 2. Source Material Slots in cluster & individual remapping
			if (materialGroups.empty())
			{
				ImGui::TextDisabled("No shapes with materials in cluster.");
			}
			else
			{
				ImGui::Text("Material Slots (%zu):", materialGroups.size());
				for (const auto& [srcMatId, group] : materialGroups)
				{
					ImGui::PushID(static_cast<int>(srcMatId));
					const auto& srcMat = ctx.services->materials2D().get(srcMatId);
					ImGui::ColorButton(
						"##src_swatch", ImVec4(srcMat.color.r, srcMat.color.g, srcMat.color.b, srcMat.color.a),
						ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(18.0f, 18.0f));
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("Original slot: [%d] %s", static_cast<int>(srcMatId),
										  MaterialEditorView::getMaterialName(srcMatId, ctx).c_str());
					}
					ImGui::SameLine();
					std::string srcLabel =
						MaterialEditorView::getMaterialName(srcMatId, ctx) + " (" + std::to_string(group.count) + ")";
					ImGui::TextUnformatted(srcLabel.c_str());

					ImGui::SameLine();
					ImGui::TextDisabled("->");
					ImGui::SameLine();
					if (!group.isMixed)
					{
						const auto& curMat = ctx.services->materials2D().get(group.currentMaterial);
						ImGui::ColorButton(
							"##cur_swatch", ImVec4(curMat.color.r, curMat.color.g, curMat.color.b, curMat.color.a),
							ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(14.0f, 14.0f));
						ImGui::SameLine();
					}
					ImGui::SetNextItemWidth((std::max)(90.0f, ImGui::GetContentRegionAvail().x));
					std::string comboPreview =
						group.isMixed ? "Mixed" : MaterialEditorView::getMaterialName(group.currentMaterial, ctx);
					if (ImGui::BeginCombo("##remap_combo", comboPreview.c_str()))
					{
						for (int t = 0; t < 16; ++t)
						{
							ImGui::PushID(t);
							const auto& tMat = ctx.services->materials2D().get(static_cast<uint16_t>(t));
							ImGui::ColorButton(
								"##combo_swatch", ImVec4(tMat.color.r, tMat.color.g, tMat.color.b, tMat.color.a),
								ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(14.0f, 14.0f));
							ImGui::SameLine();
							std::string tName = MaterialEditorView::getMaterialName(static_cast<uint16_t>(t), ctx);
							bool isSelected = !group.isMixed && (group.currentMaterial == static_cast<uint16_t>(t));
							if (ImGui::Selectable(tName.c_str(), isSelected))
							{
								const uint16_t targetMat = static_cast<uint16_t>(t);
								if (group.isMixed || targetMat != group.currentMaterial ||
									(restData.hasAssetMaterialDefaults && targetMat == srcMatId))
								{
									MaterialEditorView::reassignClusterMaterial(*cluster, restData, srcMatId, targetMat,
																				ctx);
								}
							}
							if (isSelected)
							{
								ImGui::SetItemDefaultFocus();
							}
							ImGui::PopID();
						}
						ImGui::EndCombo();
					}
					ImGui::PopID();
				}
			}

			if (anyMaterialModified)
			{
				ImGui::Spacing();
				const char* resetLabel =
					restData.hasAssetMaterialDefaults ? "Reset Materials to Asset Defaults" : "Reset Materials";
				if (ImGui::Button(resetLabel, ImVec2(-1.0f, 22.0f)))
				{
					MaterialEditorView::resetClusterMaterials(*cluster, restData, ctx);
				}
			}

			ImGui::Spacing();
			if (ImGui::Button("Customize Scene Materials...", ImVec2(-1.0f, 22.0f)))
			{
				ctx.selectMaterialsTab = true;
			}
		}

		// Member Entities & Local Names (clickable to inspect individual entities)
		ImGui::Spacing();
		if (ImGui::CollapsingHeader("Member Entities", ImGuiTreeNodeFlags_DefaultOpen))
		{
			std::unordered_map<Entity, std::string> entityToLocalName;
			for (const auto& [localName, entity] : cluster->localNames)
			{
				entityToLocalName[entity] = localName;
			}

			for (Entity e : cluster->entities)
			{
				std::string entLabel;
				auto itName = entityToLocalName.find(e);
				if (itName != entityToLocalName.end())
				{
					entLabel = itName->second + " (#" + std::to_string(static_cast<uint32_t>(e)) + ")";
				}
				else
				{
					entLabel = "Entity #" + std::to_string(static_cast<uint32_t>(e));
				}

				if (ctx.registry->hasComponent<RigidBody2D>(e))
				{
					auto& rb = ctx.registry->getComponent<RigidBody2D>(e);
					if (rb.type == BodyType::Fixed || rb.isFixed)
					{
						entLabel += " [Fixed]";
					}
					else
					{
						entLabel += " [m=" + std::to_string(rb.mass).substr(0, 4) + "]";
					}
				}

				if (ImGui::Selectable((entLabel + "##c_insp_" + std::to_string(static_cast<uint32_t>(e))).c_str(),
									  false))
				{
					sceneOps.selectEntity(e, false);
					ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(e)};
					ctx.hasShiftAnchor = true;
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Click to inspect and edit components for this entity.");
				}
			}
		}

		ImGui::Spacing();
		ImGui::Separator();
		if (ImGui::Button("Destroy Cluster", ImVec2(-1.0f, 26.0f)))
		{
			sceneOps.deleteSelected();
		}
	}

	void InspectorView::renderEntityInspector(EditorContext& ctx, SceneOperations& sceneOps,
											  ExternalToolsManager& toolsMgr)
	{
		Entity e = ctx.selectedEntity;
		ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Entity #%u", e.id);

		auto* parentCluster = ctx.services->clusters().getClusterForEntity(e);
		if (parentCluster)
		{
			ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Belongs to Cluster: %s", parentCluster->name.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Select Cluster##from_ent"))
			{
				sceneOps.selectCluster(parentCluster->id, false);
				ctx.shiftAnchorItem = {HierarchyItemType::Cluster, parentCluster->id};
				ctx.hasShiftAnchor = true;
				return;
			}

			for (const auto& [localName, ent] : parentCluster->localNames)
			{
				if (ent == e)
				{
					ImGui::TextDisabled("Local Name: '%s'", localName.c_str());
					break;
				}
			}
		}
		ImGui::Separator();

		// 1. Identity: Unique Name
		std::string currentName = ctx.services->names().getName(e);
		std::snprintf(ctx.entityNameBuf, sizeof(ctx.entityNameBuf), "%s", currentName.c_str());
		if (ImGui::InputText("Unique Name", ctx.entityNameBuf, sizeof(ctx.entityNameBuf)))
		{
			if (ctx.entityNameBuf[0] == '\0')
			{
				ctx.services->names().removeName(e);
				ctx.services->clusters().clearEntityOverride(e, ClusterOverrideFlag::GlobalName);
			}
			else
			{
				ctx.services->names().setName(e, ctx.entityNameBuf);
				ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::GlobalName);
			}
			ctx.isSceneDirty = true;
		}

		// 2. Identity: Tags
		ImGui::Spacing();
		ImGui::Text("Tags:");
		std::vector<std::string> tags = ctx.services->tags().getTags(e);
		for (const auto& tag : tags)
		{
			ImGui::PushID(tag.c_str());
			ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.5f, 1.0f), "[%s]", tag.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("x"))
			{
				ctx.services->tags().removeTag(e, tag);
				ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::CustomTags);
				ctx.isSceneDirty = true;
			}
			else
			{
				ImGui::SameLine();
			}
			ImGui::PopID();
		}

		ImGui::NewLine();
		ImGui::SetNextItemWidth(120.0f);
		ImGui::InputTextWithHint("##EntityAddTag", "New tag...", ctx.newTagBuf, sizeof(ctx.newTagBuf));
		ImGui::SameLine();
		if (ImGui::Button("Add Tag") && ctx.newTagBuf[0] != '\0')
		{
			ctx.services->tags().addTag(e, ctx.newTagBuf);
			ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::CustomTags);
			ctx.newTagBuf[0] = '\0';
			ctx.isSceneDirty = true;
		}

		ImGui::Separator();

		// 3. Transform
		if (ctx.registry->hasComponent<Transform>(e))
		{
			if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& t = ctx.registry->getComponent<Transform>(e);
				float p[3] = {t.position.x, t.position.y, t.position.z};
				if (ImGui::DragFloat3("Position", p, 0.1f))
				{
					vec2 delta(p[0] - t.position.x, p[1] - t.position.y);
					t.position = vec3(p[0], p[1], p[2]);
					ctx.registry->setComponentDirty(t);
					if (ctx.registry->hasComponent<Shape>(e))
					{
						auto& s = ctx.registry->getComponent<Shape>(e);
						sceneOps.offsetShapeParameters(s, delta);
						ctx.registry->setComponentDirty(s);
					}
					if (ctx.registry->hasComponent<RigidBody2D>(e))
					{
						ctx.simulation2D->setPosition(ctx.registry->getComponent<RigidBody2D>(e).simulationId,
													  vec2(p[0], p[1]));
					}
					ShapeBindingSystem::update(*ctx.registry);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::Position);
					ctx.isSceneDirty = true;
				}

				float r[3] = {t.rotation.x, t.rotation.y, t.rotation.z};
				if (ImGui::DragFloat3("Rotation", r, 0.05f))
				{
					t.rotation = vec3(r[0], r[1], r[2]);
					ctx.registry->setComponentDirty(t);
					ShapeBindingSystem::update(*ctx.registry);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::Rotation);
					ctx.isSceneDirty = true;
				}

				float s[3] = {t.scale.x, t.scale.y, t.scale.z};
				if (ImGui::DragFloat3("Scale", s, 0.05f))
				{
					t.scale = vec3(s[0], s[1], s[2]);
					ctx.registry->setComponentDirty(t);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::Scale);
					ctx.isSceneDirty = true;
				}

				if (e != ctx.services->render().getCameraEntity())
				{
					if (ImGui::Button("Remove Transform", ImVec2(-1.0f, 22.0f)))
					{
						ctx.registry->getComponentManager<Transform>()->removeData(e);
						ctx.registry->freeRemovedComponents();
						ctx.isSceneDirty = true;
					}
				}
			}
		}

		// 4. Shape Component & Parameter Bindings (shared widgets)
		if (ctx.registry->hasComponent<Shape>(e))
		{
			const std::string missingShapePath = sceneOps.getMissingShapeAssetPath(e, false);
			if (!missingShapePath.empty())
			{
				ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.2f, 1.0f), "Missing Shape Asset: %s",
								   std::filesystem::path(missingShapePath).filename().string().c_str());
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", missingShapePath.c_str());
				}
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.42f, 0.08f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.52f, 0.14f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.62f, 0.34f, 0.06f, 1.0f));
				if (ImGui::Button("Fix Missing Asset...", ImVec2(-1.0f, 24.0f)))
				{
					sceneOps.requestOpenMissingAssetsModal();
				}
				ImGui::PopStyleColor(3);
			}

			ctx.shapeInspectorState.layerEditEntity = ctx.layerEditEntity;
			ctx.shapeInspectorState.layerEditValue = ctx.layerEditValue;

			Shared::ShapeInspectorCallbacks shapeCb;
			shapeCb.onModified = [&](uint32_t overrideFlags)
			{
				if (overrideFlags != ClusterOverrideFlag::None)
				{
					ctx.services->clusters().markEntityOverride(e, overrideFlags);
				}
				ctx.isSceneDirty = true;
			};
			shapeCb.onEditCustomShape = [&](const std::string& filePath) { toolsMgr.launchShapeEditor(filePath); };
			shapeCb.onReloadCustomShape = [&](const std::string& filePath) { sceneOps.reloadCustomShape(filePath); };
			shapeCb.onRemoveShape = [&](Entity ent)
			{
				ctx.registry->getComponentManager<Shape>()->removeData(ent);
				ctx.registry->freeRemovedComponents();
				ctx.worldRenderContext->shapesNeedUpdate = true;
				ctx.isSceneDirty = true;
			};
			shapeCb.onSetLayer = [&](Entity ent, uint16_t newLayer) { sceneOps.setShapeLayer(ent, newLayer); };
			shapeCb.onMoveOrder = [&](Entity ent, int delta) { sceneOps.moveShapeOrderInLayer(ent, delta); };
			shapeCb.onMoveToEdge = [&](Entity ent, bool toEnd) { sceneOps.moveShapeToLayerEdge(ent, toEnd); };

			Shared::renderShapeInspector(e, *ctx.registry, *ctx.services, *ctx.worldRenderContext,
										 ctx.shapeInspectorState, shapeCb);

			ctx.layerEditEntity = ctx.shapeInspectorState.layerEditEntity;
			ctx.layerEditValue = ctx.shapeInspectorState.layerEditValue;

			Shared::ShapeBindingInspectorCallbacks bindCb;
			bindCb.onModified = [&]()
			{
				ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::ShapeParamBindings);
				ctx.isSceneDirty = true;
			};
			bindCb.onStartViewportPick = [&](const Shared::ShapeBindingPickRequest& req)
			{
				if (ctx.isSimulating)
				{
					return;
				}
				ctx.clearDragState();
				ctx.clearBoxSelectState();
				ctx.bindingPick = req;
			};
			bindCb.getCandidates = [&]() -> std::vector<Shared::ShapeBindingCandidate>
			{
				std::vector<Shared::ShapeBindingCandidate> result;
				const Entity camEntity = ctx.services->render().getCameraEntity();
				auto* ownerCluster = ctx.services->clusters().getClusterForEntity(e);

				auto appendCandidate = [&](Entity cand)
				{
					if (cand == camEntity || cand == e || !ctx.registry->isEntityAlive(cand) ||
						!ctx.registry->hasComponent<Transform>(cand) ||
						ctx.services->serialization().isBlacklisted(cand))
						return;
					auto* candCluster = ctx.services->clusters().getClusterForEntity(cand);
					std::string label = sceneOps.formatEntityLabel(cand, candCluster ? candCluster : ownerCluster);
					if (label.rfind("Entity ", 0) == 0 && ctx.registry->hasComponent<Dot>(cand))
					{
						label = "Dot (" + label + ")";
					}
					if (candCluster && candCluster != ownerCluster && !candCluster->name.empty())
					{
						label = candCluster->name + " / " + label;
					}
					result.push_back({cand, std::move(label)});
				};

				std::unordered_set<Entity> added;
				if (ownerCluster)
				{
					for (Entity member : ownerCluster->entities)
					{
						if (added.insert(member).second)
							appendCandidate(member);
					}
				}
				auto tArr = ctx.registry->getComponentArray<Transform>();
				if (tArr)
				{
					for (size_t i = 0; i < tArr->getSize(); ++i)
					{
						Entity cand = tArr->getEntityAtIdx(i);
						if (added.insert(cand).second)
							appendCandidate(cand);
					}
				}
				return result;
			};
			bindCb.getShapeCandidates = [&]() -> std::vector<Shared::ShapeBindingCandidate>
			{
				std::vector<Shared::ShapeBindingCandidate> result;
				const Entity camEntity = ctx.services->render().getCameraEntity();
				auto* ownerCluster = ctx.services->clusters().getClusterForEntity(e);

				auto appendCandidate = [&](Entity cand)
				{
					if (cand == camEntity || cand == e || !ctx.registry->isEntityAlive(cand) ||
						!ctx.registry->hasComponent<Shape>(cand) || ctx.services->serialization().isBlacklisted(cand))
						return;
					auto* candCluster = ctx.services->clusters().getClusterForEntity(cand);
					std::string label = sceneOps.formatEntityLabel(cand, candCluster ? candCluster : ownerCluster);
					if (label.rfind("Entity ", 0) == 0)
					{
						const auto& cs = ctx.registry->getComponent<Shape>(cand);
						label = Shared::getShapeDisplayName(cs, ctx.services->shapes()) + " (" + label + ")";
					}
					if (candCluster && candCluster != ownerCluster && !candCluster->name.empty())
					{
						label = candCluster->name + " / " + label;
					}
					result.push_back({cand, std::move(label)});
				};

				std::unordered_set<Entity> added;
				if (ownerCluster)
				{
					for (Entity member : ownerCluster->entities)
					{
						if (added.insert(member).second)
							appendCandidate(member);
					}
				}
				auto sArr = ctx.registry->getComponentArray<Shape>();
				if (sArr)
				{
					for (size_t i = 0; i < sArr->getSize(); ++i)
					{
						Entity cand = sArr->getEntityAtIdx(i);
						if (added.insert(cand).second)
							appendCandidate(cand);
					}
				}
				return result;
			};

			Shared::renderShapeBindingInspector(e, *ctx.registry, *ctx.services, &ctx.bindingPick, bindCb);
		}

		// 5. RigidBody2D Component
		if (ctx.registry->hasComponent<RigidBody2D>(e))
		{
			if (ImGui::CollapsingHeader("RigidBody2D", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& rb = ctx.registry->getComponent<RigidBody2D>(e);

				const char* bodyTypes[] = {"Dynamic", "Kinematic", "Fixed"};
				int btype = static_cast<int>(rb.type);
				if (ImGui::Combo("Body Type", &btype, bodyTypes, IM_ARRAYSIZE(bodyTypes)))
				{
					rb.type = static_cast<BodyType>(btype);
					rb.isFixed = (rb.type == BodyType::Fixed);
					ctx.registry->setComponentDirty(rb);
					ctx.simulation2D->setBodyType(rb.simulationId, rb.type);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::BodyType);
					ctx.isSceneDirty = true;
				}

				if (ImGui::DragFloat("Mass", &rb.mass, 0.1f, 0.01f, 1000.0f))
				{
					ctx.registry->setComponentDirty(rb);
					ctx.simulation2D->setMass(rb.simulationId, rb.mass);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::Mass);
					ctx.isSceneDirty = true;
				}

				// Quick fix/unfix toggle
				if (rb.type != BodyType::Fixed)
				{
					if (ImGui::Button("Fix in Place (Fixed)", ImVec2(-1.0f, 22.0f)))
					{
						rb.type = BodyType::Fixed;
						rb.isFixed = true;
						ctx.registry->setComponentDirty(rb);
						ctx.simulation2D->setBodyType(rb.simulationId, BodyType::Fixed);
						ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::BodyType);
						ctx.isSceneDirty = true;
					}
				}
				else
				{
					if (ImGui::Button("Unfix (Dynamic)", ImVec2(-1.0f, 22.0f)))
					{
						rb.type = BodyType::Dynamic;
						rb.isFixed = false;
						ctx.registry->setComponentDirty(rb);
						ctx.simulation2D->setBodyType(rb.simulationId, BodyType::Dynamic);
						ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::BodyType);
						ctx.isSceneDirty = true;
					}
				}

				if (ImGui::Checkbox("Collision", &rb.enableCollision))
				{
					ctx.registry->setComponentDirty(rb);
					ctx.simulation2D->setCollisionEnabled(rb.simulationId, rb.enableCollision);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::EnableCollision);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Checkbox("Shape Collision", &rb.enableShapeCollision))
				{
					ctx.registry->setComponentDirty(rb);
					ctx.simulation2D->setShapeCollisionEnabled(rb.simulationId, rb.enableShapeCollision);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::EnableShapeCollision);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove RigidBody", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<RigidBody2D>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 6. Dot Component
		if (ctx.registry->hasComponent<Dot>(e))
		{
			if (ImGui::CollapsingHeader("Dot", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& dot = ctx.registry->getComponent<Dot>(e);
				if (ImGui::Checkbox("Static Dot", &dot.isStatic))
				{
					ctx.registry->setComponentDirty(dot);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::DotIsStatic);
					ctx.isSceneDirty = true;
				}

				if (MaterialEditorView::renderMaterialSelector("Dot Material", dot.materialId, ctx))
				{
					ctx.registry->setComponentDirty(dot);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::DotMaterial);
					ctx.worldRenderContext->shapesNeedUpdate = true;
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove Dot", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<Dot>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 7. Spring Component
		if (ctx.registry->hasComponent<Spring>(e))
		{
			if (ImGui::CollapsingHeader("Spring", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& spring = ctx.registry->getComponent<Spring>(e);

				int entA = (spring.entityA == INVALID_ENTITY) ? -1 : static_cast<int>(spring.entityA);
				int entB = (spring.entityB == INVALID_ENTITY) ? -1 : static_cast<int>(spring.entityB);

				std::string nameA = (spring.entityA != INVALID_ENTITY && ctx.registry->isEntityAlive(spring.entityA))
										? sceneOps.formatEntityLabel(spring.entityA)
										: "None";
				std::string nameB = (spring.entityB != INVALID_ENTITY && ctx.registry->isEntityAlive(spring.entityB))
										? sceneOps.formatEntityLabel(spring.entityB)
										: "None";

				ImGui::Text("Connected Entities:");
				if (ImGui::InputInt("Entity A", &entA))
				{
					spring.entityA = (entA < 0) ? INVALID_ENTITY : static_cast<Entity>(entA);
					ctx.registry->setComponentDirty(spring);
					sceneOps.syncConstraintClusterMembership(e, spring.entityA, spring.entityB);
					ctx.isSceneDirty = true;
				}
				ImGui::TextDisabled("A: %s", nameA.c_str());

				if (ImGui::InputInt("Entity B", &entB))
				{
					spring.entityB = (entB < 0) ? INVALID_ENTITY : static_cast<Entity>(entB);
					ctx.registry->setComponentDirty(spring);
					sceneOps.syncConstraintClusterMembership(e, spring.entityA, spring.entityB);
					ctx.isSceneDirty = true;
				}
				ImGui::TextDisabled("B: %s", nameB.c_str());

				if (spring.entityA != INVALID_ENTITY && spring.entityB != INVALID_ENTITY &&
					ctx.registry->isEntityAlive(spring.entityA) && ctx.registry->isEntityAlive(spring.entityB))
				{
					vec2 posA = sceneOps.getEntityPosition(spring.entityA);
					vec2 posB = sceneOps.getEntityPosition(spring.entityB);
					float curDist = glm::distance(posA, posB);
					ImGui::Text("Current Distance: %.2f", curDist);
					ImGui::SameLine();
					if (ImGui::SmallButton("Set Rest to Current"))
					{
						spring.restDistance = curDist;
						ctx.registry->setComponentDirty(spring);
						ctx.isSceneDirty = true;
					}
				}

				if (ImGui::DragFloat("Stiffness", &spring.stiffness, 0.05f, 0.0f, 1000.0f))
				{
					ctx.registry->setComponentDirty(spring);
					ctx.isSceneDirty = true;
				}

				if (ImGui::DragFloat("Rest Distance", &spring.restDistance, 0.05f, 0.0f, 1000.0f))
				{
					ctx.registry->setComponentDirty(spring);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove Spring", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<Spring>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 8. DistanceConstraint Component
		if (ctx.registry->hasComponent<DistanceConstraint>(e))
		{
			if (ImGui::CollapsingHeader("Distance Constraint", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& dc = ctx.registry->getComponent<DistanceConstraint>(e);

				int entA = (dc.entityA == INVALID_ENTITY) ? -1 : static_cast<int>(dc.entityA);
				int entB = (dc.entityB == INVALID_ENTITY) ? -1 : static_cast<int>(dc.entityB);

				std::string nameA = (dc.entityA != INVALID_ENTITY && ctx.registry->isEntityAlive(dc.entityA))
										? sceneOps.formatEntityLabel(dc.entityA)
										: "None";
				std::string nameB = (dc.entityB != INVALID_ENTITY && ctx.registry->isEntityAlive(dc.entityB))
										? sceneOps.formatEntityLabel(dc.entityB)
										: "None";

				ImGui::Text("Connected Entities:");
				if (ImGui::InputInt("Entity A", &entA))
				{
					dc.entityA = (entA < 0) ? INVALID_ENTITY : static_cast<Entity>(entA);
					ctx.registry->setComponentDirty(dc);
					sceneOps.syncConstraintClusterMembership(e, dc.entityA, dc.entityB);
					ctx.isSceneDirty = true;
				}
				ImGui::TextDisabled("A: %s", nameA.c_str());

				if (ImGui::InputInt("Entity B", &entB))
				{
					dc.entityB = (entB < 0) ? INVALID_ENTITY : static_cast<Entity>(entB);
					ctx.registry->setComponentDirty(dc);
					sceneOps.syncConstraintClusterMembership(e, dc.entityA, dc.entityB);
					ctx.isSceneDirty = true;
				}
				ImGui::TextDisabled("B: %s", nameB.c_str());

				if (dc.entityA != INVALID_ENTITY && dc.entityB != INVALID_ENTITY &&
					ctx.registry->isEntityAlive(dc.entityA) && ctx.registry->isEntityAlive(dc.entityB))
				{
					vec2 posA = sceneOps.getEntityPosition(dc.entityA);
					vec2 posB = sceneOps.getEntityPosition(dc.entityB);
					float curDist = glm::distance(posA, posB);
					ImGui::Text("Current Distance: %.2f", curDist);
					ImGui::SameLine();
					if (ImGui::SmallButton("Set Distance to Current"))
					{
						dc.distance = curDist;
						ctx.registry->setComponentDirty(dc);
						ctx.isSceneDirty = true;
					}
				}

				if (ImGui::DragFloat("Target Distance", &dc.distance, 0.05f, 0.0f, 1000.0f))
				{
					dc.distance = std::max(0.0f, dc.distance);
					ctx.registry->setComponentDirty(dc);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove Distance Constraint", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<DistanceConstraint>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 9. Light2D Component
		if (ctx.registry->hasComponent<Light2DComponent>(e))
		{
			if (ImGui::CollapsingHeader("Light 2D", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& light = ctx.registry->getComponent<Light2DComponent>(e);
				Light2DSlotInfo slotInfo;
				size_t activeLightCount = 0;
				LightingEditorView::findLight2DSlot(*ctx.registry, e, slotInfo, activeLightCount);

				if (!slotInfo.hasTransform)
				{
					ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.25f, 1.0f), "Missing Transform — light will not render.");
					if (ImGui::Button("Add Transform", ImVec2(-1.0f, 22.0f)))
					{
						auto& t = ctx.registry->addComponent<Transform>(e);
						t.position = vec3(sceneOps.getCameraCenterWorld(), 0.0f);
						ctx.registry->setComponentDirty(t);
						ctx.isSceneDirty = true;
					}
				}
				else if (!slotInfo.active)
				{
					ImGui::TextDisabled("Inactive (intensity = 0 or radius = 0)");
				}
				else if (slotInfo.slotIndex >= static_cast<int>(WeirdRenderer::MAX_LIGHTS_2D))
				{
					ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "Not rendered: %zu active lights (max %zu).",
									   activeLightCount, WeirdRenderer::MAX_LIGHTS_2D);
				}
				else
				{
					ImGui::TextDisabled("Slot %d / %zu", slotInfo.slotIndex + 1, WeirdRenderer::MAX_LIGHTS_2D);
				}

				const char* lightTypes[] = {"Directional", "Point", "Cone"};
				int typeIdx = static_cast<int>(light.type);
				if (ImGui::Combo("Light Type", &typeIdx, lightTypes, IM_ARRAYSIZE(lightTypes)))
				{
					light.type = static_cast<Light2DType>(typeIdx);
					if (light.type == Light2DType::Cone)
					{
						light.coneAngle = std::clamp(light.coneAngle, 0.5f, 180.0f);
						light.conePenumbra = std::clamp(light.conePenumbra, 0.0f, light.coneAngle);
						light.coneTilt = std::clamp(light.coneTilt, 0.0f, 45.0f);
					}
					ctx.registry->setComponentDirty(light);
					ctx.isSceneDirty = true;
				}

				float col[3] = {light.color.r, light.color.g, light.color.b};
				if (ImGui::ColorEdit3("Color", col))
				{
					light.color.r = col[0];
					light.color.g = col[1];
					light.color.b = col[2];
					ctx.registry->setComponentDirty(light);
					ctx.isSceneDirty = true;
				}

				if (ImGui::DragFloat("Intensity", &light.color.a, 0.02f, 0.0f, 10.0f, "%.2f"))
				{
					light.color.a = std::max(light.color.a, 0.0f);
					ctx.registry->setComponentDirty(light);
					ctx.isSceneDirty = true;
				}

				if (light.type == Light2DType::Directional || light.type == Light2DType::Cone)
				{
					const vec2 fallbackDir =
						(light.type == Light2DType::Cone) ? vec2(0.0f, -1.0f) : vec2(0.70710678f, 0.70710678f);
					const vec2 normDir = WeirdRenderer::normalizeLightDirection2D(light.direction, fallbackDir);
					float angleDeg = glm::degrees(std::atan2(normDir.y, normDir.x));
					if (ImGui::SliderFloat("Angle (deg)", &angleDeg, -180.0f, 180.0f, "%.1f"))
					{
						const float rad = glm::radians(angleDeg);
						light.direction = vec2(std::cos(rad), std::sin(rad));
						ctx.registry->setComponentDirty(light);
						ctx.isSceneDirty = true;
					}
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(light.type == Light2DType::Directional
											  ? "Direction toward the light source (sun)."
											  : "Forward beam direction.");
					}

					float dir[2] = {light.direction.x, light.direction.y};
					if (ImGui::DragFloat2("Direction", dir, 0.05f))
					{
						const vec2 rawDir(dir[0], dir[1]);
						if (glm::dot(rawDir, rawDir) > 1e-6f)
						{
							light.direction = glm::normalize(rawDir);
						}
						ctx.registry->setComponentDirty(light);
						ctx.isSceneDirty = true;
					}
				}

				if (light.type == Light2DType::Point || light.type == Light2DType::Cone)
				{
					if (ImGui::DragFloat("Radius", &light.radius, 0.25f, 0.1f, 1000.0f, "%.2f"))
					{
						light.radius = std::max(light.radius, 0.1f);
						ctx.registry->setComponentDirty(light);
						ctx.isSceneDirty = true;
					}
				}

				if (light.type == Light2DType::Cone)
				{
					if (ImGui::SliderFloat("Cone Half-Angle", &light.coneAngle, 0.5f, 180.0f, "%.1f deg"))
					{
						light.conePenumbra = std::min(light.conePenumbra, light.coneAngle);
						ctx.registry->setComponentDirty(light);
						ctx.isSceneDirty = true;
					}
					if (ImGui::SliderFloat("Cone Penumbra", &light.conePenumbra, 0.0f, light.coneAngle, "%.1f deg"))
					{
						ctx.registry->setComponentDirty(light);
						ctx.isSceneDirty = true;
					}
					if (ImGui::SliderFloat("Cone Tilt", &light.coneTilt, 0.0f, 45.0f, "%.1f deg"))
					{
						ctx.registry->setComponentDirty(light);
						ctx.isSceneDirty = true;
					}
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("Elevation tilt into the 2D plane (0 = sharp flat cone, higher = softer "
										  "rounded origin).");
					}
				}

				if (ImGui::Checkbox("Cast Shadows", &light.castShadows))
				{
					ctx.registry->setComponentDirty(light);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove Light 2D", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<Light2DComponent>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 10. Camera Component
		if (ctx.registry->hasComponent<ECS::Camera>(e))
		{
			if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& cam = ctx.registry->getComponent<ECS::Camera>(e);

				if (ImGui::DragFloat("Near Plane", &cam.nearPlane, 0.05f, 0.001f, 100.0f))
				{
					ctx.registry->setComponentDirty(cam);
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Far Plane", &cam.farPlane, 1.0f, 1.0f, 10000.0f))
				{
					ctx.registry->setComponentDirty(cam);
					ctx.isSceneDirty = true;
				}

				if (e != ctx.services->render().getCameraEntity())
				{
					if (ImGui::Button("Remove Camera", ImVec2(-1.0f, 22.0f)))
					{
						ctx.registry->getComponentManager<ECS::Camera>()->removeData(e);
						ctx.registry->freeRemovedComponents();
						ctx.isSceneDirty = true;
					}
				}
				else
				{
					ImGui::TextDisabled("(Active Main Viewport Camera)");
				}
			}
		}

		// 11. TextRenderer Component
		if (ctx.registry->hasComponent<TextRenderer>(e))
		{
			if (ImGui::CollapsingHeader("Text Renderer", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& tr = ctx.registry->getComponent<TextRenderer>(e);

				char textBuf[33];
				std::snprintf(textBuf, sizeof(textBuf), "%s", tr.text.c_str());
				if (ImGui::InputText("Text", textBuf, sizeof(textBuf)))
				{
					tr.text = textBuf;
					ctx.registry->setComponentDirty(tr);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::TextContent);
					ctx.isSceneDirty = true;
				}

				if (MaterialEditorView::renderMaterialSelector("Text Material", tr.material, ctx))
				{
					ctx.registry->setComponentDirty(tr);
					ctx.services->clusters().markEntityOverride(e, ClusterOverrideFlag::TextMaterial);
					ctx.isSceneDirty = true;
				}

				const char* hAligns[] = {"Left", "Center", "Right"};
				int hIdx = static_cast<int>(tr.horizontalAlignment);
				if (ImGui::Combo("Horizontal Align", &hIdx, hAligns, IM_ARRAYSIZE(hAligns)))
				{
					tr.horizontalAlignment = static_cast<TextRenderer::HorizontalAlignment>(hIdx);
					ctx.registry->setComponentDirty(tr);
					ctx.isSceneDirty = true;
				}

				const char* vAligns[] = {"Top", "Center", "Bottom"};
				int vIdx = static_cast<int>(tr.verticalAlignment);
				if (ImGui::Combo("Vertical Align", &vIdx, vAligns, IM_ARRAYSIZE(vAligns)))
				{
					tr.verticalAlignment = static_cast<TextRenderer::VerticalAlignment>(vIdx);
					ctx.registry->setComponentDirty(tr);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove Text Renderer", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<TextRenderer>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		if (ctx.registry->hasComponent<UITextRenderer>(e))
		{
			if (ImGui::CollapsingHeader("UI Text Renderer", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& tr = ctx.registry->getComponent<UITextRenderer>(e);

				char textBuf[33];
				std::snprintf(textBuf, sizeof(textBuf), "%s", tr.text.c_str());
				if (ImGui::InputText("Text##UI", textBuf, sizeof(textBuf)))
				{
					tr.text = textBuf;
					ctx.registry->setComponentDirty(tr);
					ctx.isSceneDirty = true;
				}

				if (MaterialEditorView::renderMaterialSelector("Text Material##UI", tr.material, ctx))
				{
					ctx.registry->setComponentDirty(tr);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove UI Text Renderer", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<UITextRenderer>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 12. FlyMovement Components
		if (ctx.registry->hasComponent<ECS::FlyMovement2D>(e))
		{
			if (ImGui::CollapsingHeader("Fly Movement 2D", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& fly = ctx.registry->getComponent<ECS::FlyMovement2D>(e);
				if (ImGui::DragFloat("Speed", &fly.speed, 0.1f, 0.0f, 100.0f))
				{
					ctx.registry->setComponentDirty(fly);
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Scroll Speed", &fly.scrollSpeed, 0.1f, 0.0f, 100.0f))
				{
					ctx.registry->setComponentDirty(fly);
					ctx.isSceneDirty = true;
				}
				if (ImGui::Checkbox("Smooth", &fly.isSmooth))
				{
					ctx.registry->setComponentDirty(fly);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove Fly Movement 2D", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<ECS::FlyMovement2D>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		if (ctx.registry->hasComponent<ECS::FlyMovement>(e))
		{
			if (ImGui::CollapsingHeader("Fly Movement (3D)", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& fly = ctx.registry->getComponent<ECS::FlyMovement>(e);
				if (ImGui::DragFloat("Speed", &fly.speed, 0.1f, 0.0f, 100.0f))
				{
					ctx.registry->setComponentDirty(fly);
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Sensitivity", &fly.sensitivity, 0.01f, 0.0f, 10.0f))
				{
					ctx.registry->setComponentDirty(fly);
					ctx.isSceneDirty = true;
				}

				if (ImGui::Button("Remove Fly Movement", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<ECS::FlyMovement>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 13. Button Components
		if (ctx.registry->hasComponent<ShapeButton>(e))
		{
			if (ImGui::CollapsingHeader("Shape Button", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& btn = ctx.registry->getComponent<ShapeButton>(e);
				if (ImGui::DragFloat("Modifier Amount", &btn.modifierAmount, 0.05f))
				{
					ctx.registry->setComponentDirty(btn);
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Click Padding", &btn.clickPadding, 0.5f, 0.0f, 100.0f))
				{
					ctx.registry->setComponentDirty(btn);
					ctx.isSceneDirty = true;
				}
				if (ImGui::Checkbox("Require Click Start", &btn.requireClickStart))
				{
					ctx.registry->setComponentDirty(btn);
					ctx.isSceneDirty = true;
				}
				ImGui::Text("Hovered: %s", btn.hovered ? "True" : "False");

				if (ImGui::Button("Remove Shape Button", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<ShapeButton>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		if (ctx.registry->hasComponent<ShapeToggle>(e))
		{
			if (ImGui::CollapsingHeader("Shape Toggle", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto& tog = ctx.registry->getComponent<ShapeToggle>(e);
				if (ImGui::Checkbox("Active", &tog.active))
				{
					ctx.registry->setComponentDirty(tog);
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Modifier Amount", &tog.modifierAmount, 0.05f))
				{
					ctx.registry->setComponentDirty(tog);
					ctx.isSceneDirty = true;
				}
				if (ImGui::DragFloat("Click Padding", &tog.clickPadding, 0.5f, 0.0f, 100.0f))
				{
					ctx.registry->setComponentDirty(tog);
					ctx.isSceneDirty = true;
				}
				ImGui::Text("Hovered: %s", tog.hovered ? "True" : "False");

				if (ImGui::Button("Remove Shape Toggle", ImVec2(-1.0f, 22.0f)))
				{
					ctx.registry->getComponentManager<ShapeToggle>()->removeData(e);
					ctx.registry->freeRemovedComponents();
					ctx.isSceneDirty = true;
				}
			}
		}

		// 14. Attached Scripts and Custom Components
		auto allCompTypes = ctx.registry->getComponentTypes(e);
		for (size_t compID : allCompTypes)
		{
			std::string compName = ctx.registry->getComponentName(compID);

			if (compName == "Transform" || compName == "Shape" || compName == "ShapeParamBindings" ||
				compName == "RigidBody2D" || compName == "Dot" || compName == "UIDot" || compName == "UIShape" ||
				compName == "Spring" || compName == "DistanceConstraint" || compName == "Light2DComponent" ||
				compName == "TextRenderer" || compName == "UITextRenderer" || compName == "Camera" ||
				compName == "ShapeButton" || compName == "ShapeToggle" || compName == "FlyMovement" ||
				compName == "FlyMovement2D")
			{
				continue;
			}

			std::string headerTitle = (compName == "Unknown")
										  ? ("Missing Script (Type ID: " + std::to_string(compID) + ")")
										  : (compName + " (Script)");

			ImGui::PushID(static_cast<int>(compID));
			if (ImGui::CollapsingHeader(headerTitle.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
			{
				ImGui::TextColored(ImVec4(0.9f, 0.7f, 0.3f, 1.0f),
								   compName == "Unknown" ? "Missing script or unregistered component type."
														 : "Custom component / script attached.");
				ImGui::BulletText("Component Name: %s", compName.c_str());
				ImGui::BulletText("Type ID: %zu", compID);
			}
			ImGui::PopID();
		}

		ImGui::Spacing();
		ImGui::Separator();
		if (e != ctx.services->render().getCameraEntity() && !ctx.registry->hasComponent<Light2DComponent>(e))
		{
			if (ImGui::Button("+ Add Light 2D", ImVec2(-1.0f, 22.0f)))
			{
				if (!ctx.registry->hasComponent<Transform>(e))
				{
					auto& t = ctx.registry->addComponent<Transform>(e);
					t.position = vec3(sceneOps.getEntityPosition(e), 0.0f);
					ctx.registry->setComponentDirty(t);
				}
				auto& light = ctx.registry->addComponent<Light2DComponent>(e);
				light.type = Light2DType::Point;
				light.color = vec4(1.0f, 0.90f, 0.72f, 1.5f);
				light.radius = 12.0f;
				light.castShadows = true;
				ctx.registry->setComponentDirty(light);
				ctx.isSceneDirty = true;
			}
		}
		if (ImGui::Button("Delete Entity", ImVec2(-1.0f, 26.0f)))
		{
			sceneOps.deleteSelected();
		}
	}
} // namespace WeirdEngine::Tools::SceneEd

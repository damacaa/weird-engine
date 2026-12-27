#include "scene-editor/ui/ContentBrowserView.h"
#include "scene-editor/services/ExternalToolsManager.h"
#include "scene-editor/services/SceneOperations.h"

#include "ToolsSession.h"
#include "weird-engine.h"
#include "weird-renderer/components/Shape.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <imgui.h>
#include <json/json.h>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>

namespace WeirdEngine::Tools::SceneEd
{
	namespace
	{
		struct AssetFolderNode
		{
			std::string relPath;
			std::map<std::string, AssetFolderNode> subfolders;
			std::vector<const AssetInfo*> files;
		};

		std::string normalizeRelFolder(std::string rel)
		{
			std::replace(rel.begin(), rel.end(), '\\', '/');
			while (!rel.empty() && rel.front() == '/')
			{
				rel.erase(rel.begin());
			}
			while (!rel.empty() && rel.back() == '/')
			{
				rel.pop_back();
			}
			return rel;
		}

		std::string getParentRelFolder(const AssetInfo& asset)
		{
			std::string rel = !asset.relativePath.empty() ? asset.relativePath : asset.fileName;
			std::replace(rel.begin(), rel.end(), '\\', '/');
			const size_t slash = rel.rfind('/');
			return (slash == std::string::npos) ? std::string() : rel.substr(0, slash);
		}

		void insertFolderPath(AssetFolderNode& root, const std::string& folderRel)
		{
			std::string clean = normalizeRelFolder(folderRel);
			AssetFolderNode* current = &root;
			std::string built;
			size_t start = 0;
			while (start < clean.size())
			{
				const size_t slash = clean.find('/', start);
				const std::string segment =
					(slash == std::string::npos) ? clean.substr(start) : clean.substr(start, slash - start);
				if (!segment.empty())
				{
					built = built.empty() ? segment : (built + "/" + segment);
					AssetFolderNode& next = current->subfolders[segment];
					if (next.relPath.empty())
					{
						next.relPath = built;
					}
					current = &next;
				}
				if (slash == std::string::npos)
				{
					break;
				}
				start = slash + 1;
			}
		}

		template <typename Pred>
		AssetFolderNode buildAssetFolderTree(const std::vector<AssetInfo>& allAssets,
											 const std::vector<std::string>& allFolders, Pred&& matchesFilter,
											 bool includeAllFolders, const std::string& searchStr)
		{
			AssetFolderNode root;
			if (includeAllFolders)
			{
				for (const auto& folderRel : allFolders)
				{
					insertFolderPath(root, folderRel);
				}
			}
			else if (!searchStr.empty())
			{
				for (const auto& folderRel : allFolders)
				{
					std::string folderLower = folderRel;
					std::transform(folderLower.begin(), folderLower.end(), folderLower.begin(),
								   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
					if (folderLower.find(searchStr) != std::string::npos)
					{
						insertFolderPath(root, folderRel);
					}
				}
			}

			for (const auto& asset : allAssets)
			{
				if (!matchesFilter(asset))
				{
					continue;
				}
				std::string rel = !asset.relativePath.empty() ? asset.relativePath : asset.fileName;
				std::replace(rel.begin(), rel.end(), '\\', '/');

				AssetFolderNode* current = &root;
				std::string built;
				size_t start = 0;
				while (true)
				{
					const size_t slash = rel.find('/', start);
					if (slash == std::string::npos)
					{
						current->files.push_back(&asset);
						break;
					}
					const std::string segment = rel.substr(start, slash - start);
					if (!segment.empty())
					{
						built = built.empty() ? segment : (built + "/" + segment);
						AssetFolderNode& next = current->subfolders[segment];
						if (next.relPath.empty())
						{
							next.relPath = built;
						}
						current = &next;
					}
					start = slash + 1;
				}
			}
			return root;
		}
	} // namespace

	bool ContentBrowserView::relocateAssetFile(const std::filesystem::path& srcPath,
											   const std::filesystem::path& dstPath, EditorContext& ctx,
											   SceneOperations& sceneOps)
	{
		if (!ctx.project.isOpen() || srcPath.empty() || dstPath.empty())
		{
			return false;
		}

		std::error_code ec;
		if (!std::filesystem::exists(srcPath, ec) || ec)
		{
			Logger::error("[SceneEditor] Cannot relocate asset: source file not found at " + srcPath.string());
			return false;
		}

		const std::string srcNorm = ToolsSession::normalizePath(srcPath.string());
		const std::string dstNorm = ToolsSession::normalizePath(dstPath.string());
		if (srcNorm == dstNorm)
		{
			return false;
		}

		if (std::filesystem::exists(dstPath, ec) && !ec)
		{
			Logger::error("[SceneEditor] Cannot relocate asset: destination already exists at " + dstPath.string());
			return false;
		}

		std::string ext = srcPath.extension().string();
		std::transform(ext.begin(), ext.end(), ext.begin(),
					   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

		// Phase 1: Resolve & collect all in-memory and on-disk references BEFORE renaming while srcPath still exists.
		const bool isCurrentScene = (ext == ".weirdscene" && !ctx.currentScenePath.empty() &&
									 ToolsSession::normalizePath(ctx.currentScenePath) == srcNorm);
		const bool isLastProjectScene =
			(ext == ".weirdscene" && ToolsSession::normalizePath(ToolsSession::getInstance().getLastSceneForProject(
										 ctx.project.getRoot().string())) == srcNorm);

		std::vector<uint32_t> affectedClusterIds;
		if (ext == ".weirdcluster" && ctx.services)
		{
			for (const auto& c : ctx.services->clusters().getAll())
			{
				if (c.assetPath.empty())
				{
					continue;
				}
				const std::filesystem::path resolvedA = sceneOps.resolveClusterPath(c.assetPath);
				const std::string resolvedB =
					ctx.services->resources().resolveAssetPath(c.assetPath, ctx.currentScenePath);
				if (ToolsSession::normalizePath(resolvedA.string()) == srcNorm ||
					ToolsSession::normalizePath(resolvedB) == srcNorm)
				{
					affectedClusterIds.push_back(c.id);
				}
			}
		}

		std::unordered_set<ShapeId> affectedShapeIds;
		if (ext == ".weirdshape" && ctx.services && ctx.registry)
		{
			auto checkShapeId = [&](ShapeId id)
			{
				if (id == 0 || affectedShapeIds.count(id) > 0)
				{
					return;
				}
				const auto* cd = ctx.services->shapes().getCustomShapeData(id);
				if (!cd || cd->filePath.empty())
				{
					return;
				}
				const std::string resolvedCd =
					ctx.services->resources().resolveAssetPath(cd->filePath, ctx.currentScenePath);
				if (ToolsSession::normalizePath(cd->filePath) == srcNorm ||
					ToolsSession::normalizePath(resolvedCd) == srcNorm)
				{
					affectedShapeIds.insert(id);
				}
			};

			if (auto shapeArr = ctx.registry->getComponentArray<Shape>())
			{
				for (size_t i = 0; i < shapeArr->getSize(); ++i)
				{
					checkShapeId(shapeArr->getDataAtIdx(i).distanceFieldId);
				}
			}
			if (auto uiArr = ctx.registry->getComponentArray<UIShape>())
			{
				for (size_t i = 0; i < uiArr->getSize(); ++i)
				{
					checkShapeId(uiArr->getDataAtIdx(i).distanceFieldId);
				}
			}
		}

		struct PendingJsonUpdate
		{
			std::filesystem::path filePath;
			nlohmann::json doc;
			bool isClusterFile = false;
			std::vector<size_t> clusterIndices;
			std::vector<std::pair<size_t, bool>> entityShapeRefs; // (entityIndex, isUIShape)
		};
		std::vector<PendingJsonUpdate> diskUpdates;

		auto matchesSrcRef = [&](const std::string& rawRef, const std::filesystem::path& docPath) -> bool
		{
			if (rawRef.empty())
			{
				return false;
			}
			const std::string resolved =
				ctx.services ? ctx.services->resources().resolveAssetPath(rawRef, docPath.string()) : rawRef;
			if (ToolsSession::normalizePath(resolved) == srcNorm)
			{
				return true;
			}
			const std::filesystem::path fromAssets = ctx.project.getAssetsPath() / rawRef;
			return ToolsSession::normalizePath(fromAssets.string()) == srcNorm;
		};

		if (ext == ".weirdcluster" || ext == ".weirdshape")
		{
			std::vector<std::pair<std::filesystem::path, bool>> candidates;
			for (const auto& s : ctx.project.getScenes())
			{
				candidates.emplace_back(s.fullPath, false);
			}
			if (ext == ".weirdshape")
			{
				for (const auto& c : ctx.project.getClusters())
				{
					candidates.emplace_back(c.fullPath, true);
				}
			}

			for (const auto& [docPath, isClusterFile] : candidates)
			{
				std::ifstream inFile(docPath);
				if (!inFile.is_open())
				{
					continue;
				}
				nlohmann::json doc;
				try
				{
					inFile >> doc;
				}
				catch (const std::exception& ex)
				{
					Logger::warning("[SceneEditor] Skipping JSON update for " + docPath.string() + ": " + ex.what());
					continue;
				}

				PendingJsonUpdate upd;
				upd.filePath = docPath;
				upd.isClusterFile = isClusterFile;

				if (ext == ".weirdcluster" && doc.contains("clusters") && doc["clusters"].is_array())
				{
					for (size_t i = 0; i < doc["clusters"].size(); ++i)
					{
						const auto& cj = doc["clusters"][i];
						if (cj.is_object() && cj.contains("assetPath") && cj["assetPath"].is_string() &&
							matchesSrcRef(cj["assetPath"].get<std::string>(), docPath))
						{
							upd.clusterIndices.push_back(i);
						}
					}
				}
				else if (ext == ".weirdshape" && doc.contains("entities") && doc["entities"].is_array())
				{
					for (size_t i = 0; i < doc["entities"].size(); ++i)
					{
						const auto& ej = doc["entities"][i];
						if (!ej.is_object())
						{
							continue;
						}
						if (ej.contains("shape") && ej["shape"].is_object() && ej["shape"].contains("assetPath") &&
							ej["shape"]["assetPath"].is_string() &&
							matchesSrcRef(ej["shape"]["assetPath"].get<std::string>(), docPath))
						{
							upd.entityShapeRefs.emplace_back(i, false);
						}
						if (ej.contains("uiShape") && ej["uiShape"].is_object() &&
							ej["uiShape"].contains("assetPath") && ej["uiShape"]["assetPath"].is_string() &&
							matchesSrcRef(ej["uiShape"]["assetPath"].get<std::string>(), docPath))
						{
							upd.entityShapeRefs.emplace_back(i, true);
						}
					}
				}

				if (!upd.clusterIndices.empty() || !upd.entityShapeRefs.empty())
				{
					upd.doc = std::move(doc);
					diskUpdates.push_back(std::move(upd));
				}
			}
		}

		// Phase 2: Rename / move the asset file on disk.
		const std::filesystem::path dstDir = dstPath.parent_path();
		ec.clear();
		std::filesystem::create_directories(dstDir, ec);
		if (ec)
		{
			Logger::error("[SceneEditor] Failed to create target folder " + dstDir.string() + ": " + ec.message());
			return false;
		}

		ec.clear();
		std::filesystem::rename(srcPath, dstPath, ec);
		if (ec)
		{
			Logger::error("[SceneEditor] Failed to relocate asset " + srcPath.string() + " to " + dstPath.string() +
						  ": " + ec.message());
			return false;
		}

		// Phase 3: Rewrite matched project files on disk and update active in-memory references.
		size_t updatedDiskFiles = 0;
		bool updatedCurrentSceneOnDisk = false;
		const std::string currentSceneNorm =
			!ctx.currentScenePath.empty() ? ToolsSession::normalizePath(ctx.currentScenePath) : std::string();
		const std::string newStem = dstPath.stem().string();

		for (auto& upd : diskUpdates)
		{
			const std::string newPortable =
				ctx.services ? ctx.services->resources().makePortableAssetPath(dstPath.string(), upd.filePath.string())
							 : ctx.project.getRelativeAssetPath(dstPath.string());

			for (size_t idx : upd.clusterIndices)
			{
				auto& cj = upd.doc["clusters"][idx];
				cj["assetPath"] = newPortable;
				cj["type"] = newStem;
			}
			for (const auto& [entIdx, isUIShape] : upd.entityShapeRefs)
			{
				auto& ej = upd.doc["entities"][entIdx];
				if (isUIShape)
				{
					ej["uiShape"]["assetPath"] = newPortable;
				}
				else
				{
					ej["shape"]["assetPath"] = newPortable;
				}
			}

			std::ofstream outFile(upd.filePath);
			if (!outFile.is_open())
			{
				Logger::error("[SceneEditor] Failed to update asset references in " + upd.filePath.string());
				continue;
			}
			outFile << upd.doc.dump(2);
			outFile.close();
			++updatedDiskFiles;

			if (!currentSceneNorm.empty() && ToolsSession::normalizePath(upd.filePath.string()) == currentSceneNorm)
			{
				updatedCurrentSceneOnDisk = true;
			}
			if (upd.isClusterFile)
			{
				ec.clear();
				auto writeTime = std::filesystem::last_write_time(upd.filePath, ec);
				if (!ec)
				{
					ctx.clusterAssetWriteTimes[ShapeService::normalizePath(upd.filePath.string())] = writeTime;
				}
			}
		}

		if (isCurrentScene)
		{
			ctx.currentScenePath = dstPath.string();
		}
		if (isCurrentScene || isLastProjectScene)
		{
			ToolsSession::getInstance().setLastSceneForProject(ctx.project.getRoot().string(), dstPath.string());
		}

		if (ext == ".weirdcluster" && !affectedClusterIds.empty() && ctx.services)
		{
			const std::string newPortable =
				ctx.services->resources().makePortableAssetPath(dstPath.string(), ctx.currentScenePath);
			for (uint32_t cId : affectedClusterIds)
			{
				if (ClusterInstance* c = ctx.services->clusters().getById(cId))
				{
					c->assetPath = newPortable;
					c->type = newStem;
				}
			}

			ctx.clusterAssetWriteTimes.erase(ShapeService::normalizePath(srcPath.string()));
			ec.clear();
			auto writeTime = std::filesystem::last_write_time(dstPath, ec);
			if (!ec)
			{
				ctx.clusterAssetWriteTimes[ShapeService::normalizePath(dstPath.string())] = writeTime;
			}
			if (ctx.currentScenePath.empty() || !updatedCurrentSceneOnDisk)
			{
				ctx.isSceneDirty = true;
			}
		}
		else if (ext == ".weirdshape" && !affectedShapeIds.empty() && ctx.services && ctx.registry)
		{
			const ShapeId newId = ctx.services->shapes().loadCustomShape(dstPath.string());
			if (newId != 0)
			{
				if (auto shapeArr = ctx.registry->getComponentArray<Shape>())
				{
					for (size_t i = 0; i < shapeArr->getSize(); ++i)
					{
						auto& s = shapeArr->getDataAtIdx(i);
						if (affectedShapeIds.count(s.distanceFieldId) > 0)
						{
							s.distanceFieldId = newId;
							ctx.registry->setComponentDirty(s);
						}
					}
				}
				if (auto uiArr = ctx.registry->getComponentArray<UIShape>())
				{
					for (size_t i = 0; i < uiArr->getSize(); ++i)
					{
						auto& s = uiArr->getDataAtIdx(i);
						if (affectedShapeIds.count(s.distanceFieldId) > 0)
						{
							s.distanceFieldId = newId;
							ctx.registry->setComponentDirty(s);
						}
					}
				}
				if (ctx.worldRenderContext)
				{
					ctx.worldRenderContext->shapesNeedUpdate = true;
				}
				if (ctx.uiRenderContext)
				{
					ctx.uiRenderContext->shapesNeedUpdate = true;
				}
				if (ctx.currentScenePath.empty() || !updatedCurrentSceneOnDisk)
				{
					ctx.isSceneDirty = true;
				}
			}
		}

		Logger::log("[SceneEditor] Relocated asset: " + srcPath.string() + " -> " + dstPath.string() + " (updated " +
					std::to_string(updatedDiskFiles) + " project file(s))");
		ctx.project.scanAssets();
		sceneOps.refreshMissingAssets(true);
		return true;
	}

	void ContentBrowserView::moveAssetToFolder(const std::filesystem::path& srcPath, const std::string& targetRelFolder,
											   EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (!ctx.project.isOpen() || srcPath.empty())
		{
			return;
		}
		const std::filesystem::path dstDir =
			targetRelFolder.empty() ? ctx.project.getAssetsPath() : (ctx.project.getAssetsPath() / targetRelFolder);
		relocateAssetFile(srcPath, dstDir / srcPath.filename(), ctx, sceneOps);
	}

	void ContentBrowserView::renameAsset(const std::filesystem::path& srcPath, const std::string& newStem,
										 EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (!ctx.project.isOpen() || srcPath.empty())
		{
			return;
		}

		std::string trimmed = newStem;
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
		{
			trimmed.erase(trimmed.begin());
		}
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
		{
			trimmed.pop_back();
		}
		if (trimmed.empty() || trimmed.find('/') != std::string::npos || trimmed.find('\\') != std::string::npos ||
			trimmed.find("..") != std::string::npos)
		{
			Logger::error("[SceneEditor] Invalid asset name: " + newStem);
			return;
		}

		const std::string ext = srcPath.extension().string();
		std::string extLower = ext;
		std::transform(extLower.begin(), extLower.end(), extLower.begin(),
					   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		std::string trimmedLower = trimmed;
		std::transform(trimmedLower.begin(), trimmedLower.end(), trimmedLower.begin(),
					   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

		std::string finalFilename = trimmed;
		if (!ext.empty() &&
			(trimmedLower.size() < extLower.size() ||
			 trimmedLower.compare(trimmedLower.size() - extLower.size(), extLower.size(), extLower) != 0))
		{
			finalFilename += ext;
		}

		relocateAssetFile(srcPath, srcPath.parent_path() / finalFilename, ctx, sceneOps);
	}
	void ContentBrowserView::renderAssetBrowserTab(EditorContext& ctx, SceneOperations& sceneOps,
												   ExternalToolsManager& toolsMgr)
	{
		if (!ctx.project.isOpen())
		{
			ImGui::TextColored(ImVec4(0.9f, 0.6f, 0.2f, 1.0f), "No project open.");
			if (ImGui::Button("Open Project Folder...", ImVec2(-1.0f, 30.0f)))
			{
				sceneOps.confirmIfDirty([&ctx]() { ctx.project.openFolderDialog(); });
			}
			return;
		}

		// Filter buttons
		const char* filters[] = {"All", "Scenes", "Clusters", "Shapes"};
		ImGui::Text("Filter:");
		ImGui::SameLine();
		for (int i = 0; i < 4; ++i)
		{
			if (i > 0)
				ImGui::SameLine();
			bool active = (ctx.assetFilterType == i);
			if (active)
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.5f, 0.8f, 1.0f));
			if (ImGui::Button(filters[i]))
			{
				ctx.assetFilterType = i;
			}
			if (active)
				ImGui::PopStyleColor();
		}

		// Search & compact Refresh button
		const float refreshBtnW = 58.0f;
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		ImGui::SetNextItemWidth((std::max)(60.0f, ImGui::GetContentRegionAvail().x - refreshBtnW - spacing));
		ImGui::InputTextWithHint("##AssetSearch", "Search assets...", ctx.assetSearchBuf, sizeof(ctx.assetSearchBuf));
		ImGui::SameLine();
		if (ImGui::Button("Refresh", ImVec2(refreshBtnW, 0.0f)))
		{
			ctx.project.scanAssets();
			sceneOps.refreshMissingAssets(false);
		}
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Rescan project assets folder");
		}

		// Compact creation bar
		const float createBtnW = (std::max)(40.0f, (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f);
		if (ImGui::Button("+ Cluster", ImVec2(createBtnW, 0.0f)))
		{
			ctx.openNewClusterModal = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("+ Shape", ImVec2(createBtnW, 0.0f)))
		{
			ctx.openNewShapeModal = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("+ Folder", ImVec2(createBtnW, 0.0f)))
		{
			m_newFolderParentRel.clear();
			m_newFolderNameBuf[0] = '\0';
			m_openNewFolderModal = true;
		}

		ImGui::Separator();

		ImGui::BeginChild("##AssetList", ImVec2(0.0f, 0.0f), true);

		std::string searchStr(ctx.assetSearchBuf);
		std::transform(searchStr.begin(), searchStr.end(), searchStr.begin(), ::tolower);

		auto matchesSearch = [&](const AssetInfo& item)
		{
			if (searchStr.empty())
				return true;
			std::string nameLower = item.fileName;
			std::transform(nameLower.begin(), nameLower.end(), nameLower.begin(), ::tolower);
			if (nameLower.find(searchStr) != std::string::npos)
				return true;
			std::string relLower = item.relativePath;
			std::transform(relLower.begin(), relLower.end(), relLower.begin(), ::tolower);
			return relLower.find(searchStr) != std::string::npos;
		};

		const bool autoOpenFolders = !searchStr.empty();
		std::optional<std::pair<std::filesystem::path, std::string>> pendingMove;
		std::optional<std::filesystem::path> pendingDeleteFolder;

		auto acceptAssetDrop = [&](const std::string& targetRelFolder)
		{
			if (ImGui::BeginDragDropTarget())
			{
				if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_FILE_MOVE"))
				{
					const char* srcCStr = static_cast<const char*>(payload->Data);
					if (srcCStr && srcCStr[0] != '\0')
					{
						pendingMove = std::make_pair(std::filesystem::path(srcCStr), targetRelFolder);
					}
				}
				ImGui::EndDragDropTarget();
			}
		};

		auto emitAssetDragSource = [&](const AssetInfo& asset)
		{
			if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
			{
				const std::string fullStr = asset.fullPath.string();
				ImGui::SetDragDropPayload("ASSET_FILE_MOVE", fullStr.c_str(), fullStr.size() + 1);
				const ImGuiIO& io = ImGui::GetIO();
				const bool overViewport =
					!ctx.isSimulating &&
					(asset.type == AssetInfo::Type::Cluster || asset.type == AssetInfo::Type::CustomShape) &&
					io.MousePos.x >= EditorContext::LEFT_PANEL_WIDTH &&
					io.MousePos.x <= io.DisplaySize.x - EditorContext::RIGHT_PANEL_WIDTH &&
					io.MousePos.y >= ctx.menuBarHeight &&
					io.MousePos.y <= io.DisplaySize.y - EditorContext::BOTTOM_BAR_HEIGHT;
				if (overViewport)
				{
					const std::string& displayName = !asset.stem.empty() ? asset.stem : asset.fileName;
					ImGui::Text("Spawn %s", displayName.c_str());
				}
				else
				{
					ImGui::Text("Move %s", asset.fileName.c_str());
				}
				ImGui::EndDragDropSource();
			}
		};

		auto renderMoveToFolderMenu = [&](const AssetInfo& asset)
		{
			if (ImGui::BeginMenu("Move to Folder"))
			{
				const std::string currentParent = getParentRelFolder(asset);
				if (!currentParent.empty())
				{
					if (ImGui::MenuItem("(Root)"))
					{
						pendingMove = std::make_pair(asset.fullPath, std::string());
					}
				}

				bool anyFolderShown = false;
				for (const auto& folderRel : ctx.project.getFolders())
				{
					if (folderRel == currentParent)
					{
						continue;
					}
					anyFolderShown = true;
					if (ImGui::MenuItem(folderRel.c_str()))
					{
						pendingMove = std::make_pair(asset.fullPath, folderRel);
					}
				}
				if (!anyFolderShown && currentParent.empty())
				{
					ImGui::TextDisabled("No folders yet");
				}
				ImGui::Separator();
				if (ImGui::MenuItem("+ New Folder..."))
				{
					m_newFolderParentRel = currentParent;
					m_newFolderNameBuf[0] = '\0';
					m_openNewFolderModal = true;
				}
				ImGui::EndMenu();
			}
		};

		std::function<void(const AssetFolderNode&, const std::function<void(const AssetInfo&)>&)> renderTree =
			[&](const AssetFolderNode& node, const std::function<void(const AssetInfo&)>& renderFileRow)
		{
			for (const auto& [folderName, child] : node.subfolders)
			{
				if (autoOpenFolders)
				{
					ImGui::SetNextItemOpen(true, ImGuiCond_Always);
				}
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.82f, 0.45f, 1.0f));
				const bool open = ImGui::TreeNodeEx(folderName.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth);
				ImGui::PopStyleColor();
				acceptAssetDrop(child.relPath);
				if (ImGui::BeginPopupContextItem())
				{
					if (ImGui::MenuItem("New Subfolder..."))
					{
						m_newFolderParentRel = child.relPath;
						m_newFolderNameBuf[0] = '\0';
						m_openNewFolderModal = true;
					}
					const std::filesystem::path fullFolder = ctx.project.getAssetsPath() / child.relPath;
					std::error_code ec;
					const bool isEmptyDir = std::filesystem::is_directory(fullFolder, ec) && !ec &&
											std::filesystem::is_empty(fullFolder, ec);
					if (ImGui::MenuItem("Delete Empty Folder", nullptr, false, isEmptyDir))
					{
						pendingDeleteFolder = fullFolder;
					}
					ImGui::EndPopup();
				}
				if (open)
				{
					renderTree(child, renderFileRow);
					ImGui::TreePop();
				}
			}

			for (const AssetInfo* asset : node.files)
			{
				renderFileRow(*asset);
			}
		};

		auto matchesFilter = [&](const AssetInfo& item) -> bool
		{
			if (item.type != AssetInfo::Type::Scene && item.type != AssetInfo::Type::Cluster &&
				item.type != AssetInfo::Type::CustomShape)
			{
				return false;
			}
			if (ctx.assetFilterType == 1 && item.type != AssetInfo::Type::Scene)
			{
				return false;
			}
			if (ctx.assetFilterType == 2 && item.type != AssetInfo::Type::Cluster)
			{
				return false;
			}
			if (ctx.assetFilterType == 3 && item.type != AssetInfo::Type::CustomShape)
			{
				return false;
			}
			return matchesSearch(item);
		};

		// Root drop-zone header
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.68f, 0.72f, 1.0f));
		ImGui::Selectable("assets/", false, ImGuiSelectableFlags_None);
		ImGui::PopStyleColor();
		acceptAssetDrop("");
		if (ImGui::BeginPopupContextItem("AssetsRootContextMenu"))
		{
			if (ImGui::MenuItem("New Folder..."))
			{
				m_newFolderParentRel.clear();
				m_newFolderNameBuf[0] = '\0';
				m_openNewFolderModal = true;
			}
			if (ImGui::MenuItem("New Cluster..."))
			{
				ctx.openNewClusterModal = true;
			}
			if (ImGui::MenuItem("New Shape..."))
			{
				ctx.openNewShapeModal = true;
			}
			ImGui::EndPopup();
		}
		ImGui::Separator();

		const bool showTypeTags = (ctx.assetFilterType == 0);
		ImGui::PushID("UnifiedAssetsTree");
		const AssetFolderNode tree = buildAssetFolderTree(ctx.project.getAllAssets(), ctx.project.getFolders(),
														  matchesFilter, searchStr.empty(), searchStr);
		renderTree(tree,
				   [&](const AssetInfo& asset)
				   {
					   ImGui::PushID(asset.fullPath.string().c_str());
					   const std::string& displayName = !asset.stem.empty() ? asset.stem : asset.fileName;
					   const std::string& tooltipPath =
						   !asset.relativePath.empty() ? asset.relativePath : asset.fileName;

					   if (asset.type == AssetInfo::Type::Scene)
					   {
						   if (showTypeTags)
						   {
							   ImGui::TextColored(ImVec4(0.45f, 0.75f, 1.0f, 1.0f), "[Scn]");
							   ImGui::SameLine(0.0f, 4.0f);
						   }
						   if (ImGui::Selectable(displayName.c_str()))
						   {
							   sceneOps.requestLoadScene(asset.fullPath.string());
						   }
						   emitAssetDragSource(asset);
						   if (ImGui::IsItemHovered())
						   {
							   ImGui::SetTooltip("Click to load: %s", tooltipPath.c_str());
						   }
						   if (ImGui::BeginPopupContextItem())
						   {
							   if (ImGui::MenuItem("Load Scene"))
							   {
								   sceneOps.requestLoadScene(asset.fullPath.string());
							   }
							   if (ImGui::MenuItem("Rename..."))
							   {
								   m_pendingRenameAssetPath = asset.fullPath;
								   std::snprintf(m_renameAssetBuf, sizeof(m_renameAssetBuf), "%s", asset.stem.c_str());
								   m_openRenameAssetModal = true;
							   }
							   renderMoveToFolderMenu(asset);
							   ImGui::Separator();
							   if (ImGui::MenuItem("Delete..."))
							   {
								   m_pendingDeleteAssetPath = asset.fullPath;
								   m_pendingDeleteAssetLabel = tooltipPath;
								   m_openDeleteAssetModal = true;
							   }
							   ImGui::EndPopup();
						   }
					   }
					   else if (asset.type == AssetInfo::Type::Cluster)
					   {
						   if (showTypeTags)
						   {
							   ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.32f, 1.0f), "[Cls]");
							   ImGui::SameLine(0.0f, 4.0f);
						   }
						   const float deleteBtnW = 24.0f;
						   const float selectableW = (std::max)(40.0f, ImGui::GetContentRegionAvail().x - deleteBtnW -
																		   ImGui::GetStyle().ItemSpacing.x);
						   if (ImGui::Selectable(displayName.c_str(), false, 0, ImVec2(selectableW, 0.0f)))
						   {
							   toolsMgr.launchClusterEditor(asset.fullPath.string());
						   }
						   emitAssetDragSource(asset);
						   if (ImGui::IsItemHovered())
						   {
							   ImGui::SetTooltip("Click to edit: %s", tooltipPath.c_str());
						   }
						   if (ImGui::BeginPopupContextItem())
						   {
							   if (ImGui::MenuItem("Spawn in Scene"))
							   {
								   sceneOps.spawnCluster(asset.fullPath.string(), sceneOps.getCameraCenterWorld());
							   }
							   if (ImGui::MenuItem("Edit in Cluster Editor"))
							   {
								   toolsMgr.launchClusterEditor(asset.fullPath.string());
							   }
							   if (ImGui::MenuItem("Reload Instances in Scene"))
							   {
								   sceneOps.reloadClustersFromAsset(asset.fullPath.string());
							   }
							   if (ImGui::MenuItem("Rename..."))
							   {
								   m_pendingRenameAssetPath = asset.fullPath;
								   std::snprintf(m_renameAssetBuf, sizeof(m_renameAssetBuf), "%s", asset.stem.c_str());
								   m_openRenameAssetModal = true;
							   }
							   renderMoveToFolderMenu(asset);
							   ImGui::Separator();
							   if (ImGui::MenuItem("Delete..."))
							   {
								   m_pendingDeleteAssetPath = asset.fullPath;
								   m_pendingDeleteAssetLabel = tooltipPath;
								   m_openDeleteAssetModal = true;
							   }
							   ImGui::EndPopup();
						   }
						   ImGui::SameLine();
						   ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.16f, 0.16f, 0.8f));
						   ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.22f, 0.22f, 1.0f));
						   ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.55f, 0.14f, 0.14f, 1.0f));
						   if (ImGui::SmallButton("X"))
						   {
							   m_pendingDeleteAssetPath = asset.fullPath;
							   m_pendingDeleteAssetLabel = tooltipPath;
							   m_openDeleteAssetModal = true;
						   }
						   ImGui::PopStyleColor(3);
						   if (ImGui::IsItemHovered())
						   {
							   ImGui::SetTooltip("Delete asset file");
						   }
					   }
					   else if (asset.type == AssetInfo::Type::CustomShape)
					   {
						   if (showTypeTags)
						   {
							   ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.55f, 1.0f), "[Shp]");
							   ImGui::SameLine(0.0f, 4.0f);
						   }
						   const float deleteBtnW = 24.0f;
						   const float selectableW = (std::max)(40.0f, ImGui::GetContentRegionAvail().x - deleteBtnW -
																		   ImGui::GetStyle().ItemSpacing.x);
						   if (ImGui::Selectable(displayName.c_str(), false, 0, ImVec2(selectableW, 0.0f)))
						   {
							   toolsMgr.launchShapeEditor(asset.fullPath.string());
						   }
						   emitAssetDragSource(asset);
						   if (ImGui::IsItemHovered())
						   {
							   ImGui::SetTooltip("Click to edit: %s", tooltipPath.c_str());
						   }
						   if (ImGui::BeginPopupContextItem())
						   {
							   if (ImGui::MenuItem("Add to Scene"))
							   {
								   sceneOps.spawnCustomShape(asset.fullPath.string(), sceneOps.getCameraCenterWorld());
							   }
							   if (ImGui::MenuItem("Edit in Shape Editor"))
							   {
								   toolsMgr.launchShapeEditor(asset.fullPath.string());
							   }
							   if (ImGui::MenuItem("Reload in Scene"))
							   {
								   sceneOps.reloadCustomShape(asset.fullPath.string());
							   }
							   if (ImGui::MenuItem("Rename..."))
							   {
								   m_pendingRenameAssetPath = asset.fullPath;
								   std::snprintf(m_renameAssetBuf, sizeof(m_renameAssetBuf), "%s", asset.stem.c_str());
								   m_openRenameAssetModal = true;
							   }
							   renderMoveToFolderMenu(asset);
							   ImGui::Separator();
							   if (ImGui::MenuItem("Delete..."))
							   {
								   m_pendingDeleteAssetPath = asset.fullPath;
								   m_pendingDeleteAssetLabel = tooltipPath;
								   m_openDeleteAssetModal = true;
							   }
							   ImGui::EndPopup();
						   }
						   ImGui::SameLine();
						   ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.16f, 0.16f, 0.8f));
						   ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.22f, 0.22f, 1.0f));
						   ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.55f, 0.14f, 0.14f, 1.0f));
						   if (ImGui::SmallButton("X"))
						   {
							   m_pendingDeleteAssetPath = asset.fullPath;
							   m_pendingDeleteAssetLabel = tooltipPath;
							   m_openDeleteAssetModal = true;
						   }
						   ImGui::PopStyleColor(3);
						   if (ImGui::IsItemHovered())
						   {
							   ImGui::SetTooltip("Delete asset file");
						   }
					   }
					   ImGui::PopID();
				   });
		ImGui::PopID();

		// Empty-space drop target at the bottom of the list to move dragged assets back to assets/ root
		const ImVec2 avail = ImGui::GetContentRegionAvail();
		if (avail.y > 4.0f)
		{
			ImGui::Dummy(ImVec2((std::max)(1.0f, avail.x), avail.y));
			acceptAssetDrop("");
		}

		// Execute deferred file/folder mutations outside the tree iteration
		if (pendingMove.has_value())
		{
			moveAssetToFolder(pendingMove->first, pendingMove->second, ctx, sceneOps);
		}
		if (pendingDeleteFolder.has_value())
		{
			std::error_code ec;
			if (std::filesystem::remove(*pendingDeleteFolder, ec) && !ec)
			{
				Logger::log("[SceneEditor] Deleted empty folder: " + pendingDeleteFolder->string());
				ctx.project.scanAssets();
			}
			else
			{
				Logger::error("[SceneEditor] Failed to delete folder: " + pendingDeleteFolder->string() +
							  (ec ? (" (" + ec.message() + ")") : ""));
			}
		}

		// Modals for creating new assets
		if (ctx.openNewClusterModal)
		{
			ImGui::OpenPopup("Create New Cluster");
			ctx.openNewClusterModal = false;
		}
		if (ImGui::BeginPopupModal("Create New Cluster", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Enter name for the new cluster asset:");
			bool enterPressed = ImGui::InputText("##NewClusterName", ctx.newClusterNameBuf,
												 sizeof(ctx.newClusterNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::Spacing();
			if (ImGui::Button("Create & Open", ImVec2(120.0f, 0.0f)) || enterPressed)
			{
				toolsMgr.createNewClusterAsset(ctx.newClusterNameBuf);
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (ctx.openNewShapeModal)
		{
			ImGui::OpenPopup("Create New Shape");
			ctx.openNewShapeModal = false;
		}
		if (ImGui::BeginPopupModal("Create New Shape", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Enter name for the new custom shape asset:");
			bool enterPressed = ImGui::InputText("##NewShapeName", ctx.newShapeNameBuf, sizeof(ctx.newShapeNameBuf),
												 ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::Spacing();
			if (ImGui::Button("Create & Open", ImVec2(120.0f, 0.0f)) || enterPressed)
			{
				toolsMgr.createNewShapeAsset(ctx.newShapeNameBuf);
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (m_openDeleteAssetModal)
		{
			ImGui::OpenPopup("Delete Asset");
			m_openDeleteAssetModal = false;
		}
		if (ImGui::BeginPopupModal("Delete Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Delete this asset file?");
			ImGui::Spacing();
			ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "%s", m_pendingDeleteAssetLabel.c_str());
			ImGui::Spacing();
			ImGui::TextDisabled("This will permanently remove the file from disk.");
			ImGui::Spacing();

			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.20f, 0.20f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.80f, 0.26f, 0.26f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.55f, 0.14f, 0.14f, 1.0f));
			if (ImGui::Button("Delete", ImVec2(100.0f, 0.0f)))
			{
				std::error_code ec;
				if (std::filesystem::remove(m_pendingDeleteAssetPath, ec) && !ec)
				{
					Logger::log("[SceneEditor] Deleted asset file: " + m_pendingDeleteAssetPath.string());
					ctx.project.scanAssets();
					sceneOps.refreshMissingAssets(true);
				}
				else
				{
					Logger::error("[SceneEditor] Failed to delete asset file: " + m_pendingDeleteAssetPath.string() +
								  (ec ? (" (" + ec.message() + ")") : ""));
				}
				m_pendingDeleteAssetPath.clear();
				m_pendingDeleteAssetLabel.clear();
				ImGui::CloseCurrentPopup();
			}
			ImGui::PopStyleColor(3);
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				m_pendingDeleteAssetPath.clear();
				m_pendingDeleteAssetLabel.clear();
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (m_openNewFolderModal)
		{
			ImGui::OpenPopup("Create New Folder");
			m_openNewFolderModal = false;
		}
		if (ImGui::BeginPopupModal("Create New Folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			const std::string parentLabel =
				m_newFolderParentRel.empty() ? "assets/" : ("assets/" + m_newFolderParentRel + "/");
			ImGui::Text("Parent: %s", parentLabel.c_str());
			ImGui::Text("Enter folder name:");
			const bool enterPressed =
				ImGui::InputText("##NewFolderName", m_newFolderNameBuf, sizeof(m_newFolderNameBuf),
								 ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::Spacing();
			if (ImGui::Button("Create", ImVec2(100.0f, 0.0f)) || enterPressed)
			{
				std::string cleaned = normalizeRelFolder(m_newFolderNameBuf);
				bool hasTraversal = false;
				size_t start = 0;
				while (start < cleaned.size())
				{
					const size_t slash = cleaned.find('/', start);
					const std::string seg =
						(slash == std::string::npos) ? cleaned.substr(start) : cleaned.substr(start, slash - start);
					if (seg == "..")
					{
						hasTraversal = true;
						break;
					}
					if (slash == std::string::npos)
					{
						break;
					}
					start = slash + 1;
				}
				if (!cleaned.empty() && !hasTraversal)
				{
					const std::string fullRel =
						m_newFolderParentRel.empty() ? cleaned : (m_newFolderParentRel + "/" + cleaned);
					const std::filesystem::path targetDir = ctx.project.getAssetsPath() / fullRel;
					std::error_code ec;
					if (std::filesystem::create_directories(targetDir, ec) ||
						(!ec && std::filesystem::is_directory(targetDir, ec)))
					{
						Logger::log("[SceneEditor] Created folder: " + targetDir.string());
						ctx.project.scanAssets();
					}
					else
					{
						Logger::error("[SceneEditor] Failed to create folder: " + targetDir.string() +
									  (ec ? (" (" + ec.message() + ")") : ""));
					}
				}
				m_newFolderNameBuf[0] = '\0';
				m_newFolderParentRel.clear();
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				m_newFolderNameBuf[0] = '\0';
				m_newFolderParentRel.clear();
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		if (m_openRenameAssetModal)
		{
			ImGui::OpenPopup("Rename Asset");
			m_openRenameAssetModal = false;
		}
		if (ImGui::BeginPopupModal("Rename Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Current: %s", m_pendingRenameAssetPath.filename().string().c_str());
			ImGui::Text("Enter new name:");
			const bool enterPressed = ImGui::InputText("##RenameAssetInput", m_renameAssetBuf, sizeof(m_renameAssetBuf),
													   ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::Spacing();
			if (ImGui::Button("Rename", ImVec2(100.0f, 0.0f)) || enterPressed)
			{
				renameAsset(m_pendingRenameAssetPath, m_renameAssetBuf, ctx, sceneOps);
				m_pendingRenameAssetPath.clear();
				m_renameAssetBuf[0] = '\0';
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				m_pendingRenameAssetPath.clear();
				m_renameAssetBuf[0] = '\0';
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		ImGui::EndChild();
	}
} // namespace WeirdEngine::Tools::SceneEd

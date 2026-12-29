#include "scene-editor/ui/ContentBrowserView.h"
#include "scene-editor/services/ExternalToolsManager.h"
#include "scene-editor/services/SceneOperations.h"

#include "ToolsSession.h"
#include "weird-engine.h"
#include "weird-engine/CompactJson.h"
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
#include <unordered_map>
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

		void drawClusterAssetIcon()
		{
			const float lineH = ImGui::GetTextLineHeight();
			const float size = lineH;
			const ImVec2 pos = ImGui::GetCursorScreenPos();
			ImGui::Dummy(ImVec2(size, lineH));

			ImDrawList* dl = ImGui::GetWindowDrawList();
			const float r = (std::max)(2.0f, size * 0.17f);
			const ImVec2 p0(pos.x + size * 0.50f, pos.y + size * 0.24f);
			const ImVec2 p1(pos.x + size * 0.22f, pos.y + size * 0.76f);
			const ImVec2 p2(pos.x + size * 0.78f, pos.y + size * 0.76f);

			const ImU32 linkCol = IM_COL32(235, 165, 70, 210);
			const ImU32 dotCol = IM_COL32(255, 190, 82, 255);
			const float linkW = (std::max)(1.0f, size * 0.09f);
			dl->AddLine(p0, p1, linkCol, linkW);
			dl->AddLine(p1, p2, linkCol, linkW);
			dl->AddLine(p2, p0, linkCol, linkW);
			dl->AddCircleFilled(p0, r, dotCol, 12);
			dl->AddCircleFilled(p1, r, dotCol, 12);
			dl->AddCircleFilled(p2, r, dotCol, 12);
		}

		void drawShapeAssetIcon()
		{
			const float lineH = ImGui::GetTextLineHeight();
			const float size = lineH;
			const ImVec2 pos = ImGui::GetCursorScreenPos();
			ImGui::Dummy(ImVec2(size, lineH));

			ImDrawList* dl = ImGui::GetWindowDrawList();
			const ImU32 fillCol = IM_COL32(105, 225, 138, 255);
			const ImU32 outlineCol = IM_COL32(26, 30, 34, 220);
			const float stroke = (std::max)(1.0f, size * 0.08f);

			const ImVec2 sqMin(pos.x + size * 0.12f, pos.y + size * 0.36f);
			const ImVec2 sqMax(pos.x + size * 0.66f, pos.y + size * 0.90f);
			const float rounding = size * 0.10f;
			dl->AddRectFilled(sqMin, sqMax, fillCol, rounding);

			const ImVec2 circCenter(pos.x + size * 0.62f, pos.y + size * 0.36f);
			const float circR = size * 0.27f;
			dl->AddCircleFilled(circCenter, circR, fillCol, 16);
			dl->AddCircle(circCenter, circR, outlineCol, 16, stroke);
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
			outFile << WeirdEngine::dumpCompactJson(upd.doc, 2);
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
		if (ctx.hasSelectedAsset() && ToolsSession::normalizePath(ctx.selectedAssetPath.string()) == srcNorm)
		{
			ctx.selectedAssetPath = dstPath;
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

	bool ContentBrowserView::renameFolder(const std::string& srcRelFolder, const std::string& newName,
										  EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (!ctx.project.isOpen() || srcRelFolder.empty())
		{
			return false;
		}

		std::string trimmed = newName;
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
		{
			trimmed.erase(trimmed.begin());
		}
		while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
		{
			trimmed.pop_back();
		}
		if (trimmed.empty() || trimmed == "." || trimmed == ".." || trimmed.find('/') != std::string::npos ||
			trimmed.find('\\') != std::string::npos)
		{
			Logger::error("[SceneEditor] Invalid folder name: " + newName);
			return false;
		}

		const std::filesystem::path srcDir = ctx.project.getAssetsPath() / srcRelFolder;
		const std::filesystem::path dstDir = srcDir.parent_path() / trimmed;

		std::error_code ec;
		if (!std::filesystem::is_directory(srcDir, ec) || ec)
		{
			Logger::error("[SceneEditor] Cannot rename folder: source directory not found at " + srcDir.string());
			return false;
		}

		const std::string srcDirNorm = ToolsSession::normalizePath(srcDir.string());
		const std::string dstDirNorm = ToolsSession::normalizePath(dstDir.string());
		if (srcDirNorm == dstDirNorm)
		{
			return false;
		}

		if (std::filesystem::exists(dstDir, ec) && !ec)
		{
			Logger::error("[SceneEditor] Cannot rename folder: destination already exists at " + dstDir.string());
			return false;
		}

		// Phase 1: Collect all moved asset files & references BEFORE renaming on disk.
		struct MovedFile
		{
			std::filesystem::path oldPath;
			std::filesystem::path newPath;
			std::string extLower;
		};
		std::unordered_map<std::string, MovedFile> movedFiles;

		ec.clear();
		for (const auto& entry : std::filesystem::recursive_directory_iterator(srcDir, ec))
		{
			if (ec)
			{
				break;
			}
			std::error_code fileEc;
			if (!entry.is_regular_file(fileEc) || fileEc)
			{
				continue;
			}
			std::string extLower = entry.path().extension().string();
			std::transform(extLower.begin(), extLower.end(), extLower.begin(),
						   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (extLower != ".weirdscene" && extLower != ".weirdcluster" && extLower != ".weirdshape")
			{
				continue;
			}
			const std::filesystem::path rel = std::filesystem::relative(entry.path(), srcDir, fileEc);
			if (fileEc)
			{
				continue;
			}
			const std::string oldNorm = ToolsSession::normalizePath(entry.path().string());
			movedFiles.emplace(oldNorm, MovedFile{entry.path(), dstDir / rel, std::move(extLower)});
		}

		std::optional<std::filesystem::path> newCurrentScenePath;
		if (!ctx.currentScenePath.empty())
		{
			auto it = movedFiles.find(ToolsSession::normalizePath(ctx.currentScenePath));
			if (it != movedFiles.end())
			{
				newCurrentScenePath = it->second.newPath;
			}
		}

		std::optional<std::filesystem::path> newLastProjectScenePath;
		{
			const std::string lastScene =
				ToolsSession::getInstance().getLastSceneForProject(ctx.project.getRoot().string());
			if (!lastScene.empty())
			{
				auto it = movedFiles.find(ToolsSession::normalizePath(lastScene));
				if (it != movedFiles.end())
				{
					newLastProjectScenePath = it->second.newPath;
				}
			}
		}

		struct AffectedClusterRef
		{
			uint32_t id = 0;
			std::filesystem::path oldPath;
			std::filesystem::path newPath;
		};
		std::vector<AffectedClusterRef> affectedClusters;
		if (ctx.services)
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
				auto it = movedFiles.find(ToolsSession::normalizePath(resolvedA.string()));
				if (it == movedFiles.end())
				{
					it = movedFiles.find(ToolsSession::normalizePath(resolvedB));
				}
				if (it != movedFiles.end() && it->second.extLower == ".weirdcluster")
				{
					affectedClusters.push_back({c.id, it->second.oldPath, it->second.newPath});
				}
			}
		}

		std::unordered_map<ShapeId, std::filesystem::path> affectedShapes;
		if (ctx.services && ctx.registry)
		{
			auto checkShapeId = [&](ShapeId id)
			{
				if (id == 0 || affectedShapes.count(id) > 0)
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
				auto it = movedFiles.find(ToolsSession::normalizePath(cd->filePath));
				if (it == movedFiles.end())
				{
					it = movedFiles.find(ToolsSession::normalizePath(resolvedCd));
				}
				if (it != movedFiles.end() && it->second.extLower == ".weirdshape")
				{
					affectedShapes.emplace(id, it->second.newPath);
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
			std::filesystem::path originalFilePath;
			std::filesystem::path targetFilePath;
			nlohmann::json doc;
			bool isClusterFile = false;
			std::vector<std::pair<size_t, std::filesystem::path>> clusterRefs;
			std::vector<std::tuple<size_t, bool, std::filesystem::path>> entityShapeRefs;
		};
		std::vector<PendingJsonUpdate> diskUpdates;

		auto findMovedRef = [&](const std::string& rawRef, const std::filesystem::path& docPath,
								const char* expectedExt) -> std::optional<std::filesystem::path>
		{
			if (rawRef.empty())
			{
				return std::nullopt;
			}
			const std::string resolved =
				ctx.services ? ctx.services->resources().resolveAssetPath(rawRef, docPath.string()) : rawRef;
			auto it = movedFiles.find(ToolsSession::normalizePath(resolved));
			if (it == movedFiles.end())
			{
				const std::filesystem::path fromAssets = ctx.project.getAssetsPath() / rawRef;
				it = movedFiles.find(ToolsSession::normalizePath(fromAssets.string()));
			}
			if (it != movedFiles.end() && it->second.extLower == expectedExt)
			{
				return it->second.newPath;
			}
			return std::nullopt;
		};

		if (!movedFiles.empty())
		{
			std::vector<std::pair<std::filesystem::path, bool>> candidates;
			for (const auto& s : ctx.project.getScenes())
			{
				candidates.emplace_back(s.fullPath, false);
			}
			for (const auto& c : ctx.project.getClusters())
			{
				candidates.emplace_back(c.fullPath, true);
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
				upd.originalFilePath = docPath;
				auto movedSelf = movedFiles.find(ToolsSession::normalizePath(docPath.string()));
				upd.targetFilePath = (movedSelf != movedFiles.end()) ? movedSelf->second.newPath : docPath;
				upd.isClusterFile = isClusterFile;

				if (!isClusterFile && doc.contains("clusters") && doc["clusters"].is_array())
				{
					for (size_t i = 0; i < doc["clusters"].size(); ++i)
					{
						const auto& cj = doc["clusters"][i];
						if (cj.is_object() && cj.contains("assetPath") && cj["assetPath"].is_string())
						{
							if (auto newRef =
									findMovedRef(cj["assetPath"].get<std::string>(), docPath, ".weirdcluster"))
							{
								upd.clusterRefs.emplace_back(i, *newRef);
							}
						}
					}
				}
				if (doc.contains("entities") && doc["entities"].is_array())
				{
					for (size_t i = 0; i < doc["entities"].size(); ++i)
					{
						const auto& ej = doc["entities"][i];
						if (!ej.is_object())
						{
							continue;
						}
						if (ej.contains("shape") && ej["shape"].is_object() && ej["shape"].contains("assetPath") &&
							ej["shape"]["assetPath"].is_string())
						{
							if (auto newRef =
									findMovedRef(ej["shape"]["assetPath"].get<std::string>(), docPath, ".weirdshape"))
							{
								upd.entityShapeRefs.emplace_back(i, false, *newRef);
							}
						}
						if (ej.contains("uiShape") && ej["uiShape"].is_object() &&
							ej["uiShape"].contains("assetPath") && ej["uiShape"]["assetPath"].is_string())
						{
							if (auto newRef =
									findMovedRef(ej["uiShape"]["assetPath"].get<std::string>(), docPath, ".weirdshape"))
							{
								upd.entityShapeRefs.emplace_back(i, true, *newRef);
							}
						}
					}
				}

				if (!upd.clusterRefs.empty() || !upd.entityShapeRefs.empty())
				{
					upd.doc = std::move(doc);
					diskUpdates.push_back(std::move(upd));
				}
			}
		}

		// Phase 2: Rename the folder on disk.
		ec.clear();
		std::filesystem::rename(srcDir, dstDir, ec);
		if (ec)
		{
			Logger::error("[SceneEditor] Failed to rename folder " + srcDir.string() + " to " + dstDir.string() + ": " +
						  ec.message());
			return false;
		}

		// Phase 3: Rewrite references on disk and update in-memory state.
		if (newCurrentScenePath.has_value())
		{
			ctx.currentScenePath = newCurrentScenePath->string();
		}
		if (ctx.hasSelectedAsset())
		{
			auto selIt = movedFiles.find(ToolsSession::normalizePath(ctx.selectedAssetPath.string()));
			if (selIt != movedFiles.end())
			{
				ctx.selectedAssetPath = selIt->second.newPath;
			}
		}
		if (newCurrentScenePath.has_value() || newLastProjectScenePath.has_value())
		{
			const std::filesystem::path& sceneToPersist =
				newCurrentScenePath.has_value() ? *newCurrentScenePath : *newLastProjectScenePath;
			ToolsSession::getInstance().setLastSceneForProject(ctx.project.getRoot().string(), sceneToPersist.string());
		}

		size_t updatedDiskFiles = 0;
		bool updatedCurrentSceneOnDisk = false;
		const std::string currentSceneNorm =
			!ctx.currentScenePath.empty() ? ToolsSession::normalizePath(ctx.currentScenePath) : std::string();

		for (auto& upd : diskUpdates)
		{
			for (const auto& [idx, newAssetPath] : upd.clusterRefs)
			{
				const std::string newPortable = ctx.services ? ctx.services->resources().makePortableAssetPath(
																   newAssetPath.string(), upd.targetFilePath.string())
															 : ctx.project.getRelativeAssetPath(newAssetPath.string());
				upd.doc["clusters"][idx]["assetPath"] = newPortable;
			}
			for (const auto& [entIdx, isUIShape, newAssetPath] : upd.entityShapeRefs)
			{
				const std::string newPortable = ctx.services ? ctx.services->resources().makePortableAssetPath(
																   newAssetPath.string(), upd.targetFilePath.string())
															 : ctx.project.getRelativeAssetPath(newAssetPath.string());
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

			std::ofstream outFile(upd.targetFilePath);
			if (!outFile.is_open())
			{
				Logger::error("[SceneEditor] Failed to update asset references in " + upd.targetFilePath.string());
				continue;
			}
			outFile << WeirdEngine::dumpCompactJson(upd.doc, 2);
			outFile.close();
			++updatedDiskFiles;

			if (!currentSceneNorm.empty() &&
				ToolsSession::normalizePath(upd.targetFilePath.string()) == currentSceneNorm)
			{
				updatedCurrentSceneOnDisk = true;
			}
			if (upd.isClusterFile)
			{
				ctx.clusterAssetWriteTimes.erase(ShapeService::normalizePath(upd.originalFilePath.string()));
				ec.clear();
				auto writeTime = std::filesystem::last_write_time(upd.targetFilePath, ec);
				if (!ec)
				{
					ctx.clusterAssetWriteTimes[ShapeService::normalizePath(upd.targetFilePath.string())] = writeTime;
				}
			}
		}

		bool updatedInMemory = false;
		if (!affectedClusters.empty() && ctx.services)
		{
			for (const auto& ref : affectedClusters)
			{
				const std::string newPortable =
					ctx.services->resources().makePortableAssetPath(ref.newPath.string(), ctx.currentScenePath);
				if (ClusterInstance* c = ctx.services->clusters().getById(ref.id))
				{
					c->assetPath = newPortable;
					updatedInMemory = true;
				}
				ctx.clusterAssetWriteTimes.erase(ShapeService::normalizePath(ref.oldPath.string()));
				ec.clear();
				auto writeTime = std::filesystem::last_write_time(ref.newPath, ec);
				if (!ec)
				{
					ctx.clusterAssetWriteTimes[ShapeService::normalizePath(ref.newPath.string())] = writeTime;
				}
			}
		}

		if (!affectedShapes.empty() && ctx.services && ctx.registry)
		{
			std::unordered_map<ShapeId, ShapeId> idRemap;
			for (const auto& [oldId, newPath] : affectedShapes)
			{
				const ShapeId newId = ctx.services->shapes().loadCustomShape(newPath.string());
				if (newId != 0)
				{
					idRemap.emplace(oldId, newId);
				}
			}
			if (!idRemap.empty())
			{
				if (auto shapeArr = ctx.registry->getComponentArray<Shape>())
				{
					for (size_t i = 0; i < shapeArr->getSize(); ++i)
					{
						auto& s = shapeArr->getDataAtIdx(i);
						auto it = idRemap.find(s.distanceFieldId);
						if (it != idRemap.end())
						{
							s.distanceFieldId = it->second;
							ctx.registry->setComponentDirty(s);
							updatedInMemory = true;
						}
					}
				}
				if (auto uiArr = ctx.registry->getComponentArray<UIShape>())
				{
					for (size_t i = 0; i < uiArr->getSize(); ++i)
					{
						auto& s = uiArr->getDataAtIdx(i);
						auto it = idRemap.find(s.distanceFieldId);
						if (it != idRemap.end())
						{
							s.distanceFieldId = it->second;
							ctx.registry->setComponentDirty(s);
							updatedInMemory = true;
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
			}
		}

		if (updatedInMemory && (ctx.currentScenePath.empty() || !updatedCurrentSceneOnDisk))
		{
			ctx.isSceneDirty = true;
		}

		Logger::log("[SceneEditor] Renamed folder: " + srcDir.string() + " -> " + dstDir.string() + " (updated " +
					std::to_string(updatedDiskFiles) + " project file(s))");
		ctx.project.scanAssets();
		sceneOps.refreshMissingAssets(true);
		return true;
	}
	void ContentBrowserView::renderSearchAndRefreshRow(EditorContext& ctx, SceneOperations& sceneOps,
													   const char* inputId, const char* hint, char* searchBuf,
													   size_t searchBufSize)
	{
		const float refreshBtnW = 58.0f;
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		ImGui::SetNextItemWidth((std::max)(60.0f, ImGui::GetContentRegionAvail().x - refreshBtnW - spacing));
		ImGui::InputTextWithHint(inputId, hint, searchBuf, searchBufSize);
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
	}

	void ContentBrowserView::renderDeleteButton(const AssetInfo& asset, const std::string& tooltipPath)
	{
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

	void ContentBrowserView::renderMoveToFolderSubmenu(
		const AssetInfo& asset, const EditorContext& ctx,
		std::function<void(const std::filesystem::path&, const std::string&)> onMove)
	{
		if (ImGui::BeginMenu("Move to Folder"))
		{
			const std::string currentParent = getParentRelFolder(asset);
			if (!currentParent.empty())
			{
				if (ImGui::MenuItem("(Root)"))
				{
					onMove(asset.fullPath, std::string());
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
					onMove(asset.fullPath, folderRel);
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
	}

	void ContentBrowserView::renderFolderTreeBrowser(
		EditorContext& ctx, SceneOperations& sceneOps, const char* childId, const char* treeId, const char* rootMenuId,
		const char* searchBuf, const std::function<bool(const AssetInfo&)>& typeFilter,
		const std::function<void()>& renderRootMenuExtras,
		const std::function<void(const AssetInfo&, const std::function<void(const AssetInfo&)>&)>& renderFileRow,
		float reservedBottomHeight)
	{
		const float childHeight = (reservedBottomHeight > 0.0f)
									  ? (std::max)(48.0f, ImGui::GetContentRegionAvail().y - reservedBottomHeight)
									  : 0.0f;
		ImGui::BeginChild(childId, ImVec2(0.0f, childHeight), true);

		std::string searchStr(searchBuf ? searchBuf : "");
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

		auto renderMoveMenu = [&](const AssetInfo& asset)
		{
			renderMoveToFolderSubmenu(asset, ctx, [&](const std::filesystem::path& src, const std::string& targetRel)
									  { pendingMove = std::make_pair(src, targetRel); });
		};

		std::function<void(const AssetFolderNode&)> renderTree = [&](const AssetFolderNode& node)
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
					if (ImGui::MenuItem("Rename..."))
					{
						m_pendingRenameFolderRel = child.relPath;
						std::snprintf(m_renameFolderBuf, sizeof(m_renameFolderBuf), "%s", folderName.c_str());
						m_openRenameFolderModal = true;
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
					renderTree(child);
					ImGui::TreePop();
				}
			}

			for (const AssetInfo* asset : node.files)
			{
				renderFileRow(*asset, renderMoveMenu);
			}
		};

		auto matchesFilter = [&](const AssetInfo& item) -> bool { return typeFilter(item) && matchesSearch(item); };

		// Root drop-zone header
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.68f, 0.72f, 1.0f));
		ImGui::Selectable("assets/", false, ImGuiSelectableFlags_None);
		ImGui::PopStyleColor();
		acceptAssetDrop("");
		if (ImGui::BeginPopupContextItem(rootMenuId))
		{
			if (ImGui::MenuItem("New Folder..."))
			{
				m_newFolderParentRel.clear();
				m_newFolderNameBuf[0] = '\0';
				m_openNewFolderModal = true;
			}
			if (renderRootMenuExtras)
			{
				renderRootMenuExtras();
			}
			ImGui::EndPopup();
		}
		ImGui::Separator();

		ImGui::PushID(treeId);
		const AssetFolderNode tree = buildAssetFolderTree(ctx.project.getAllAssets(), ctx.project.getFolders(),
														  matchesFilter, searchStr.empty(), searchStr);
		renderTree(tree);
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

		ImGui::EndChild();
	}

	void ContentBrowserView::renderScenesTab(EditorContext& ctx, SceneOperations& sceneOps)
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

		renderSearchAndRefreshRow(ctx, sceneOps, "##SceneSearch", "Search scenes...", ctx.sceneSearchBuf,
								  sizeof(ctx.sceneSearchBuf));

		const std::string currentSceneNorm =
			ctx.currentScenePath.empty() ? std::string() : ToolsSession::normalizePath(ctx.currentScenePath);

		const float footerHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + 4.0f;

		renderFolderTreeBrowser(
			ctx, sceneOps, "##SceneList", "ScenesTree", "ScenesRootContextMenu", ctx.sceneSearchBuf,
			[](const AssetInfo& item) { return item.type == AssetInfo::Type::Scene; },
			[&]()
			{
				if (ImGui::MenuItem("New Scene"))
				{
					sceneOps.requestNewScene();
				}
			},
			[&](const AssetInfo& asset, const std::function<void(const AssetInfo&)>& renderMoveMenu)
			{
				ImGui::PushID(asset.fullPath.string().c_str());
				const std::string& displayName = !asset.stem.empty() ? asset.stem : asset.fileName;
				const std::string& tooltipPath = !asset.relativePath.empty() ? asset.relativePath : asset.fileName;
				const bool isCurrentScene = !currentSceneNorm.empty() &&
											ToolsSession::normalizePath(asset.fullPath.string()) == currentSceneNorm;

				const float deleteBtnW = 24.0f;
				const float selectableW =
					(std::max)(40.0f, ImGui::GetContentRegionAvail().x - deleteBtnW - ImGui::GetStyle().ItemSpacing.x);
				if (ImGui::Selectable(displayName.c_str(), isCurrentScene, 0, ImVec2(selectableW, 0.0f)))
				{
					sceneOps.requestLoadScene(asset.fullPath.string());
				}
				if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
				{
					const std::string fullStr = asset.fullPath.string();
					ImGui::SetDragDropPayload("ASSET_FILE_MOVE", fullStr.c_str(), fullStr.size() + 1);
					ImGui::Text("Move %s", asset.fileName.c_str());
					ImGui::EndDragDropSource();
				}
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(isCurrentScene ? "Current scene: %s" : "Click to load: %s", tooltipPath.c_str());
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
					renderMoveMenu(asset);
					ImGui::Separator();
					if (ImGui::MenuItem("Delete..."))
					{
						m_pendingDeleteAssetPath = asset.fullPath;
						m_pendingDeleteAssetLabel = tooltipPath;
						m_openDeleteAssetModal = true;
					}
					ImGui::EndPopup();
				}
				renderDeleteButton(asset, tooltipPath);
				ImGui::PopID();
			},
			footerHeight);

		// Compact creation bar
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float createBtnW = (std::max)(40.0f, (ImGui::GetContentRegionAvail().x - spacing) * 0.5f);
		if (ImGui::Button("+ Folder", ImVec2(createBtnW, 0.0f)))
		{
			m_newFolderParentRel.clear();
			m_newFolderNameBuf[0] = '\0';
			m_openNewFolderModal = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("+ New Scene", ImVec2(createBtnW, 0.0f)))
		{
			sceneOps.requestNewScene();
		}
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

		ctx.assetFilterType = std::clamp(ctx.assetFilterType, 0, 2);

		// Filter buttons (Clusters and Shapes only; scenes live in the Scenes tab)
		const char* filters[] = {"All", "Clusters", "Shapes"};
		ImGui::Text("Filter:");
		ImGui::SameLine();
		for (int i = 0; i < 3; ++i)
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

		renderSearchAndRefreshRow(ctx, sceneOps, "##AssetSearch", "Search assets...", ctx.assetSearchBuf,
								  sizeof(ctx.assetSearchBuf));

		auto emitAssetDragSource = [&](const AssetInfo& asset)
		{
			if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
			{
				const std::string fullStr = asset.fullPath.string();
				ImGui::SetDragDropPayload("ASSET_FILE_MOVE", fullStr.c_str(), fullStr.size() + 1);
				const ImGuiIO& io = ImGui::GetIO();
				const bool overViewport = !ctx.isSimulating && io.MousePos.x >= EditorContext::LEFT_PANEL_WIDTH &&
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

		const std::string selectedAssetNorm =
			ctx.hasSelectedAsset() ? ToolsSession::normalizePath(ctx.selectedAssetPath.string()) : std::string();

		const float footerHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + 4.0f;

		renderFolderTreeBrowser(
			ctx, sceneOps, "##AssetList", "UnifiedAssetsTree", "AssetsRootContextMenu", ctx.assetSearchBuf,
			[&](const AssetInfo& item)
			{
				if (item.type != AssetInfo::Type::Cluster && item.type != AssetInfo::Type::CustomShape)
				{
					return false;
				}
				if (ctx.assetFilterType == 1 && item.type != AssetInfo::Type::Cluster)
				{
					return false;
				}
				if (ctx.assetFilterType == 2 && item.type != AssetInfo::Type::CustomShape)
				{
					return false;
				}
				return true;
			},
			[&]()
			{
				if (ImGui::MenuItem("New Cluster..."))
				{
					ctx.openNewClusterModal = true;
				}
				if (ImGui::MenuItem("New Shape..."))
				{
					ctx.openNewShapeModal = true;
				}
			},
			[&](const AssetInfo& asset, const std::function<void(const AssetInfo&)>& renderMoveMenu)
			{
				ImGui::PushID(asset.fullPath.string().c_str());
				const std::string& displayName = !asset.stem.empty() ? asset.stem : asset.fileName;
				const std::string& tooltipPath = !asset.relativePath.empty() ? asset.relativePath : asset.fileName;

				if (asset.type == AssetInfo::Type::Cluster)
				{
					drawClusterAssetIcon();
					ImGui::SameLine(0.0f, 5.0f);
					const float deleteBtnW = 24.0f;
					const float selectableW = (std::max)(40.0f, ImGui::GetContentRegionAvail().x - deleteBtnW -
																	ImGui::GetStyle().ItemSpacing.x);
					const bool isSelected = !selectedAssetNorm.empty() &&
											ToolsSession::normalizePath(asset.fullPath.string()) == selectedAssetNorm;
					if (ImGui::Selectable(displayName.c_str(), isSelected, 0, ImVec2(selectableW, 0.0f)))
					{
						ctx.deselectAll();
						ctx.selectedAssetPath = asset.fullPath;
						ctx.selectedAssetType = asset.type;
					}
					if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						toolsMgr.launchClusterEditor(asset.fullPath.string());
					}
					emitAssetDragSource(asset);
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"Click to preview in Inspector (double-click to edit, drag into viewport to spawn)\n%s",
							tooltipPath.c_str());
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
						renderMoveMenu(asset);
						ImGui::Separator();
						if (ImGui::MenuItem("Delete..."))
						{
							m_pendingDeleteAssetPath = asset.fullPath;
							m_pendingDeleteAssetLabel = tooltipPath;
							m_openDeleteAssetModal = true;
						}
						ImGui::EndPopup();
					}
					renderDeleteButton(asset, tooltipPath);
				}
				else if (asset.type == AssetInfo::Type::CustomShape)
				{
					drawShapeAssetIcon();
					ImGui::SameLine(0.0f, 5.0f);
					const float deleteBtnW = 24.0f;
					const float selectableW = (std::max)(40.0f, ImGui::GetContentRegionAvail().x - deleteBtnW -
																	ImGui::GetStyle().ItemSpacing.x);
					const bool isSelected = !selectedAssetNorm.empty() &&
											ToolsSession::normalizePath(asset.fullPath.string()) == selectedAssetNorm;
					if (ImGui::Selectable(displayName.c_str(), isSelected, 0, ImVec2(selectableW, 0.0f)))
					{
						ctx.deselectAll();
						ctx.selectedAssetPath = asset.fullPath;
						ctx.selectedAssetType = asset.type;
					}
					if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					{
						toolsMgr.launchShapeEditor(asset.fullPath.string());
					}
					emitAssetDragSource(asset);
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"Click to preview in Inspector (double-click to edit, drag into viewport to spawn)\n%s",
							tooltipPath.c_str());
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
						renderMoveMenu(asset);
						ImGui::Separator();
						if (ImGui::MenuItem("Delete..."))
						{
							m_pendingDeleteAssetPath = asset.fullPath;
							m_pendingDeleteAssetLabel = tooltipPath;
							m_openDeleteAssetModal = true;
						}
						ImGui::EndPopup();
					}
					renderDeleteButton(asset, tooltipPath);
				}
				ImGui::PopID();
			},
			footerHeight);

		// Compact creation bar
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float createBtnW = (std::max)(40.0f, (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f);
		if (ImGui::Button("+ Folder", ImVec2(createBtnW, 0.0f)))
		{
			m_newFolderParentRel.clear();
			m_newFolderNameBuf[0] = '\0';
			m_openNewFolderModal = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("+ Cluster", ImVec2(createBtnW, 0.0f)))
		{
			ctx.openNewClusterModal = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("+ Shape", ImVec2(createBtnW, 0.0f)))
		{
			ctx.openNewShapeModal = true;
		}
	}

	void ContentBrowserView::renderModals(EditorContext& ctx, SceneOperations& sceneOps, ExternalToolsManager& toolsMgr)
	{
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
					if (ctx.hasSelectedAsset() && ToolsSession::normalizePath(ctx.selectedAssetPath.string()) ==
													  ToolsSession::normalizePath(m_pendingDeleteAssetPath.string()))
					{
						ctx.clearSelectedAsset();
					}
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

		if (m_openRenameFolderModal)
		{
			ImGui::OpenPopup("Rename Folder");
			m_openRenameFolderModal = false;
		}
		if (ImGui::BeginPopupModal("Rename Folder", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Current: assets/%s", m_pendingRenameFolderRel.c_str());
			ImGui::Text("Enter new name:");
			const bool enterPressed = ImGui::InputText("##RenameFolderInput", m_renameFolderBuf,
													   sizeof(m_renameFolderBuf), ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::Spacing();
			if (ImGui::Button("Rename", ImVec2(100.0f, 0.0f)) || enterPressed)
			{
				renameFolder(m_pendingRenameFolderRel, m_renameFolderBuf, ctx, sceneOps);
				m_pendingRenameFolderRel.clear();
				m_renameFolderBuf[0] = '\0';
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel", ImVec2(80.0f, 0.0f)))
			{
				m_pendingRenameFolderRel.clear();
				m_renameFolderBuf[0] = '\0';
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}
} // namespace WeirdEngine::Tools::SceneEd

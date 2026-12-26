#include "scene-editor/services/SceneOperations.h"
#include "shared/ShapeEditorUtils.h"

#include "ToolsSession.h"
#include "weird-engine.h"
#include "weird-engine/components/FlyMovement.h"
#include "weird-engine/components/FlyMovement2D.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-engine/systems/PhysicsSystem2D.h"
#include "weird-engine/systems/Shape2DPacking.h"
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

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <imgui.h>
#include <json/json.h>
#include <limits>
#include <unordered_set>

namespace WeirdEngine::Tools::SceneEd
{
	namespace
	{
		size_t levenshteinDistance(const std::string& a, const std::string& b)
		{
			const size_t n = a.size();
			const size_t m = b.size();
			if (n == 0)
			{
				return m;
			}
			if (m == 0)
			{
				return n;
			}
			std::vector<size_t> prev(m + 1);
			std::vector<size_t> curr(m + 1);
			for (size_t j = 0; j <= m; ++j)
			{
				prev[j] = j;
			}
			for (size_t i = 1; i <= n; ++i)
			{
				curr[0] = i;
				for (size_t j = 1; j <= m; ++j)
				{
					const size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
					curr[j] = (std::min)({prev[j] + 1, curr[j - 1] + 1, prev[j - 1] + cost});
				}
				std::swap(prev, curr);
			}
			return prev[m];
		}

		std::string suggestReplacementAssetPath(const std::string& missingPath,
												const std::vector<AssetInfo>& candidates)
		{
			if (missingPath.empty() || candidates.empty())
			{
				return {};
			}

			std::string cleanMissing = missingPath;
			std::replace(cleanMissing.begin(), cleanMissing.end(), '\\', '/');
			std::filesystem::path missingP(cleanMissing);
			const std::string missingFilenameLower = Shared::toLowerAscii(missingP.filename().string());
			const std::string missingStemLower = Shared::toLowerAscii(missingP.stem().string());
			const std::string missingParentLower = Shared::toLowerAscii(missingP.parent_path().generic_string());

			int bestScore = 0;
			std::string bestPath;
			for (const auto& cand : candidates)
			{
				const std::string candFilenameLower = Shared::toLowerAscii(cand.fileName);
				const std::string candStemLower = Shared::toLowerAscii(cand.stem);
				const std::string candParentLower =
					Shared::toLowerAscii(std::filesystem::path(cand.relativePath).parent_path().generic_string());

				int score = 0;
				if (!missingFilenameLower.empty() && candFilenameLower == missingFilenameLower)
				{
					score = 1000;
					if (!missingParentLower.empty() && candParentLower == missingParentLower)
					{
						score += 50;
					}
				}
				else if (!missingStemLower.empty() && candStemLower == missingStemLower)
				{
					score = 900;
				}
				else if (!missingStemLower.empty() && !candStemLower.empty())
				{
					const size_t d = levenshteinDistance(missingStemLower, candStemLower);
					const size_t maxAllowed = (std::max)(static_cast<size_t>(2),
														 (std::max)(missingStemLower.size(), candStemLower.size()) / 3);
					if (d <= maxAllowed)
					{
						score = 500 - static_cast<int>(d) * 60;
					}
				}

				if (score > bestScore)
				{
					bestScore = score;
					bestPath = cand.fullPath.string();
				}
			}

			return (bestScore > 0) ? bestPath : std::string();
		}

	} // namespace

	void SceneOperations::refreshMissingAssets(bool recomputeSuggestions)
	{
		if (m_ctx.services == nullptr || m_ctx.registry == nullptr)
		{
			return;
		}

		struct PrevSelection
		{
			std::string path;
			bool isAutoSuggested = false;
		};
		std::unordered_map<std::string, PrevSelection> prevSelections;
		prevSelections.reserve(m_ctx.missingAssets.size());
		for (const auto& entry : m_ctx.missingAssets)
		{
			const std::string key = (entry.kind == MissingAssetKind::Cluster ? "C:" : "S:") + entry.assetPath;
			prevSelections[key] = {entry.selectedReplacementPath, entry.isAutoSuggested};
		}

		// Clean stale shape missing refs
		m_ctx.missingShapeAssetRefs.erase(
			std::remove_if(m_ctx.missingShapeAssetRefs.begin(), m_ctx.missingShapeAssetRefs.end(),
						   [this](const MissingShapeAssetRef& ref)
						   {
							   if (!m_ctx.registry->isEntityAlive(ref.entity))
							   {
								   return true;
							   }
							   if (ref.isUIShape)
							   {
								   if (!m_ctx.registry->hasComponent<UIShape>(ref.entity))
								   {
									   return true;
								   }
								   const auto& s = m_ctx.registry->getComponent<UIShape>(ref.entity);
								   return m_ctx.services->shapes().getCustomShapeData(s.distanceFieldId) != nullptr;
							   }
							   if (!m_ctx.registry->hasComponent<Shape>(ref.entity))
							   {
								   return true;
							   }
							   const auto& s = m_ctx.registry->getComponent<Shape>(ref.entity);
							   return m_ctx.services->shapes().getCustomShapeData(s.distanceFieldId) != nullptr;
						   }),
			m_ctx.missingShapeAssetRefs.end());

		std::vector<MissingAssetEntry> entries;
		std::unordered_map<std::string, size_t> keyToIndex;

		auto getOrCreateEntry = [&](MissingAssetKind kind, const std::string& assetPath) -> MissingAssetEntry&
		{
			const std::string key = (kind == MissingAssetKind::Cluster ? "C:" : "S:") + assetPath;
			auto it = keyToIndex.find(key);
			if (it != keyToIndex.end())
			{
				return entries[it->second];
			}
			MissingAssetEntry e;
			e.kind = kind;
			e.assetPath = assetPath;
			const size_t idx = entries.size();
			entries.push_back(std::move(e));
			keyToIndex[key] = idx;
			return entries[idx];
		};

		// 1. Missing cluster assets
		std::error_code ec;
		for (const auto& c : m_ctx.services->clusters().getAll())
		{
			if (c.assetPath.empty())
			{
				continue;
			}
			const std::filesystem::path resolved = resolveClusterPath(c.assetPath);
			ec.clear();
			if (!std::filesystem::exists(resolved, ec) || ec)
			{
				auto& entry = getOrCreateEntry(MissingAssetKind::Cluster, c.assetPath);
				entry.affectedClusterIds.push_back(c.id);
				entry.affectedLabels.push_back(!c.name.empty() ? c.name : ("Cluster #" + std::to_string(c.id)));
			}
		}

		// 2A. Missing custom shape assets that failed to load during loadScene
		for (const auto& ref : m_ctx.missingShapeAssetRefs)
		{
			auto& entry = getOrCreateEntry(MissingAssetKind::CustomShape, ref.assetPath);
			if (std::find(entry.affectedEntities.begin(), entry.affectedEntities.end(), ref.entity) ==
				entry.affectedEntities.end())
			{
				entry.affectedEntities.push_back(ref.entity);
				entry.affectedLabels.push_back(formatEntityLabel(ref.entity));
			}
		}

		// 2B. Loaded custom shapes whose file was deleted/renamed while scene is open
		auto checkLoadedCustomShape = [&](Entity e, ShapeId shapeId)
		{
			const auto* cd = m_ctx.services->shapes().getCustomShapeData(shapeId);
			if (cd == nullptr || cd->filePath.empty())
			{
				return;
			}
			ec.clear();
			if (!std::filesystem::exists(cd->filePath, ec) || ec)
			{
				std::string keyPath =
					m_ctx.services->resources().makePortableAssetPath(cd->filePath, m_ctx.currentScenePath);
				if (keyPath.empty())
				{
					keyPath = cd->filePath;
				}
				auto& entry = getOrCreateEntry(MissingAssetKind::CustomShape, keyPath);
				if (std::find(entry.affectedEntities.begin(), entry.affectedEntities.end(), e) ==
					entry.affectedEntities.end())
				{
					entry.affectedEntities.push_back(e);
					entry.affectedLabels.push_back(formatEntityLabel(e));
				}
			}
		};

		if (auto shapeArr = m_ctx.registry->getComponentArray<Shape>())
		{
			for (size_t i = 0; i < shapeArr->getSize(); ++i)
			{
				Entity e = shapeArr->getEntityAtIdx(i);
				if (m_ctx.registry->isEntityAlive(e))
				{
					checkLoadedCustomShape(e, shapeArr->getDataAtIdx(i).distanceFieldId);
				}
			}
		}
		if (auto uiShapeArr = m_ctx.registry->getComponentArray<UIShape>())
		{
			for (size_t i = 0; i < uiShapeArr->getSize(); ++i)
			{
				Entity e = uiShapeArr->getEntityAtIdx(i);
				if (m_ctx.registry->isEntityAlive(e))
				{
					checkLoadedCustomShape(e, uiShapeArr->getDataAtIdx(i).distanceFieldId);
				}
			}
		}

		// Restore previous selections or compute auto-suggestions
		for (auto& entry : entries)
		{
			const std::string key = (entry.kind == MissingAssetKind::Cluster ? "C:" : "S:") + entry.assetPath;
			auto prevIt = prevSelections.find(key);
			bool hasValidPrev = false;
			if (prevIt != prevSelections.end())
			{
				const auto& prev = prevIt->second;
				if (!prev.path.empty())
				{
					ec.clear();
					if (std::filesystem::exists(prev.path, ec) && !ec)
					{
						if (!recomputeSuggestions || !prev.isAutoSuggested)
						{
							entry.selectedReplacementPath = prev.path;
							entry.isAutoSuggested = prev.isAutoSuggested;
							hasValidPrev = true;
						}
					}
				}
				else if (!recomputeSuggestions)
				{
					hasValidPrev = true;
				}
			}

			if (!hasValidPrev)
			{
				const auto& candidates = (entry.kind == MissingAssetKind::Cluster) ? m_ctx.project.getClusters()
																				   : m_ctx.project.getCustomShapes();
				std::string suggested = suggestReplacementAssetPath(entry.assetPath, candidates);
				if (!suggested.empty())
				{
					entry.selectedReplacementPath = std::move(suggested);
					entry.isAutoSuggested = true;
				}
			}
		}

		m_ctx.missingAssets = std::move(entries);
	}

	size_t SceneOperations::getMissingAssetCount() const
	{
		return m_ctx.missingAssets.size();
	}

	bool SceneOperations::isClusterAssetMissing(uint32_t clusterId) const
	{
		for (const auto& entry : m_ctx.missingAssets)
		{
			if (entry.kind != MissingAssetKind::Cluster)
			{
				continue;
			}
			if (std::find(entry.affectedClusterIds.begin(), entry.affectedClusterIds.end(), clusterId) !=
				entry.affectedClusterIds.end())
			{
				return true;
			}
		}
		return false;
	}

	std::string SceneOperations::getMissingShapeAssetPath(Entity e, bool isUIShape) const
	{
		for (const auto& ref : m_ctx.missingShapeAssetRefs)
		{
			if (ref.entity == e && ref.isUIShape == isUIShape)
			{
				return ref.assetPath;
			}
		}
		for (const auto& entry : m_ctx.missingAssets)
		{
			if (entry.kind != MissingAssetKind::CustomShape)
			{
				continue;
			}
			if (std::find(entry.affectedEntities.begin(), entry.affectedEntities.end(), e) !=
				entry.affectedEntities.end())
			{
				return entry.assetPath;
			}
		}
		return {};
	}

	void SceneOperations::requestOpenMissingAssetsModal()
	{
		m_ctx.project.scanAssets();
		refreshMissingAssets(true);
		m_ctx.openMissingAssetsModal = true;
	}

	void SceneOperations::openBrowseMissingAssetDialog(MissingAssetKind kind, const std::string& originalAssetPath)
	{
		{
			std::lock_guard<std::mutex> lock(m_ctx.fileMutex);
			m_ctx.pendingBrowseAssetKind = kind;
			m_ctx.pendingBrowseOriginalPath = originalAssetPath;
			m_ctx.pendingBrowsePickedPath.clear();
		}

		static SDL_DialogFileFilter clusterFilters[1] = {{"Weird Cluster (*.weirdcluster)", "weirdcluster"}};
		static SDL_DialogFileFilter shapeFilters[1] = {{"Weird Shape (*.weirdshape)", "weirdshape"}};
		const SDL_DialogFileFilter* filters = (kind == MissingAssetKind::Cluster) ? clusterFilters : shapeFilters;
		std::string defaultPath = m_ctx.project.isOpen() ? m_ctx.project.getAssetsPath().string() : "";
		SDL_ShowOpenFileDialog(onBrowseMissingAssetCallback, this, nullptr, filters, 1,
							   defaultPath.empty() ? nullptr : defaultPath.c_str(), false);
	}

	bool SceneOperations::relinkMissingAsset(MissingAssetKind kind, const std::string& originalAssetPath,
											 const std::string& newAssetPath, bool reloadClusters)
	{
		if (!m_ctx.services || !m_ctx.registry || m_ctx.isSimulating || newAssetPath.empty())
		{
			return false;
		}

		std::error_code ec;
		if (kind == MissingAssetKind::Cluster)
		{
			std::filesystem::path resolved = resolveClusterPath(newAssetPath);
			if (!std::filesystem::exists(resolved, ec) || ec)
			{
				resolved = std::filesystem::path(newAssetPath);
				ec.clear();
				if (!std::filesystem::exists(resolved, ec) || ec)
				{
					Logger::error("[SceneEditor] Cannot relink cluster asset: file not found at " + newAssetPath);
					return false;
				}
			}

			const std::string portablePath =
				m_ctx.services->resources().makePortableAssetPath(resolved.string(), m_ctx.currentScenePath);
			const std::string newType = resolved.stem().string();

			std::vector<uint32_t> targetIds;
			for (const auto& c : m_ctx.services->clusters().getAll())
			{
				if (c.assetPath == originalAssetPath)
				{
					targetIds.push_back(c.id);
				}
			}
			if (targetIds.empty())
			{
				return false;
			}

			for (uint32_t cId : targetIds)
			{
				auto* cluster = m_ctx.services->clusters().getById(cId);
				if (!cluster)
				{
					continue;
				}
				cluster->assetPath = portablePath;
				cluster->type = newType;
				if (reloadClusters)
				{
					reloadCluster(cId);
					if (auto* reloaded = m_ctx.services->clusters().getById(cId))
					{
						reloaded->assetPath = portablePath;
						reloaded->type = newType;
					}
				}
				else
				{
					m_ctx.clusterRestData.erase(cId);
					ec.clear();
					auto writeTime = std::filesystem::last_write_time(resolved, ec);
					if (!ec)
					{
						m_ctx.clusterAssetWriteTimes[ShapeService::normalizePath(resolved.string())] = writeTime;
					}
					m_ctx.isSceneDirty = true;
					m_pendingUndoSync = true;
				}
			}

			refreshMissingAssets(false);
			Logger::log("[SceneEditor] Relinked " + std::to_string(targetIds.size()) + " cluster(s) from \"" +
						originalAssetPath + "\" to \"" + portablePath + "\".");
			return true;
		}

		// CustomShape
		std::filesystem::path resolved(newAssetPath);
		if (!std::filesystem::exists(resolved, ec) || ec)
		{
			ec.clear();
			resolved = m_ctx.services->resources().resolveAssetPath(newAssetPath, m_ctx.currentScenePath);
			if (!std::filesystem::exists(resolved, ec) || ec)
			{
				ec.clear();
				if (m_ctx.project.isOpen())
				{
					resolved = m_ctx.project.getAssetsPath() / newAssetPath;
				}
				if (!std::filesystem::exists(resolved, ec) || ec)
				{
					Logger::error("[SceneEditor] Cannot relink custom shape asset: file not found at " + newAssetPath);
					return false;
				}
			}
		}

		const ShapeId newId = m_ctx.services->shapes().loadCustomShape(resolved.string());
		if (newId == 0)
		{
			Logger::error("[SceneEditor] Failed to load replacement custom shape: " + resolved.string());
			return false;
		}

		size_t updatedCount = 0;
		for (const auto& ref : m_ctx.missingShapeAssetRefs)
		{
			if (ref.assetPath != originalAssetPath || !m_ctx.registry->isEntityAlive(ref.entity))
			{
				continue;
			}
			if (ref.isUIShape && m_ctx.registry->hasComponent<UIShape>(ref.entity))
			{
				auto& s = m_ctx.registry->getComponent<UIShape>(ref.entity);
				s.distanceFieldId = newId;
				m_ctx.registry->setComponentDirty(s);
				++updatedCount;
			}
			else if (!ref.isUIShape && m_ctx.registry->hasComponent<Shape>(ref.entity))
			{
				auto& s = m_ctx.registry->getComponent<Shape>(ref.entity);
				s.distanceFieldId = newId;
				m_ctx.registry->setComponentDirty(s);
				++updatedCount;
			}
		}

		auto matchesMissingShapeData = [&](ShapeId shapeId) -> bool
		{
			const auto* cd = m_ctx.services->shapes().getCustomShapeData(shapeId);
			if (!cd || cd->filePath.empty())
			{
				return false;
			}
			ec.clear();
			if (std::filesystem::exists(cd->filePath, ec) && !ec)
			{
				return false;
			}
			std::string keyPath =
				m_ctx.services->resources().makePortableAssetPath(cd->filePath, m_ctx.currentScenePath);
			return keyPath == originalAssetPath || cd->filePath == originalAssetPath;
		};

		if (auto shapeArr = m_ctx.registry->getComponentArray<Shape>())
		{
			for (size_t i = 0; i < shapeArr->getSize(); ++i)
			{
				Entity e = shapeArr->getEntityAtIdx(i);
				auto& s = shapeArr->getDataAtIdx(i);
				if (m_ctx.registry->isEntityAlive(e) && matchesMissingShapeData(s.distanceFieldId))
				{
					s.distanceFieldId = newId;
					m_ctx.registry->setComponentDirty(s);
					++updatedCount;
				}
			}
		}
		if (auto uiShapeArr = m_ctx.registry->getComponentArray<UIShape>())
		{
			for (size_t i = 0; i < uiShapeArr->getSize(); ++i)
			{
				Entity e = uiShapeArr->getEntityAtIdx(i);
				auto& s = uiShapeArr->getDataAtIdx(i);
				if (m_ctx.registry->isEntityAlive(e) && matchesMissingShapeData(s.distanceFieldId))
				{
					s.distanceFieldId = newId;
					m_ctx.registry->setComponentDirty(s);
					++updatedCount;
				}
			}
		}

		m_ctx.missingShapeAssetRefs.erase(std::remove_if(m_ctx.missingShapeAssetRefs.begin(),
														 m_ctx.missingShapeAssetRefs.end(),
														 [&originalAssetPath](const MissingShapeAssetRef& ref)
														 { return ref.assetPath == originalAssetPath; }),
										  m_ctx.missingShapeAssetRefs.end());

		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.uiRenderContext->shapesNeedUpdate = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		refreshMissingAssets(false);
		Logger::log("[SceneEditor] Relinked " + std::to_string(updatedCount) + " shape reference(s) from \"" +
					originalAssetPath + "\" to \"" + resolved.string() + "\".");
		return true;
	}

	int SceneOperations::relinkAllSuggestedMissingAssets(bool reloadClusters)
	{
		struct RelinkJob
		{
			MissingAssetKind kind;
			std::string originalPath;
			std::string newPath;
		};
		std::vector<RelinkJob> jobs;
		for (const auto& entry : m_ctx.missingAssets)
		{
			if (!entry.selectedReplacementPath.empty())
			{
				jobs.push_back({entry.kind, entry.assetPath, entry.selectedReplacementPath});
			}
		}
		int count = 0;
		for (const auto& job : jobs)
		{
			if (relinkMissingAsset(job.kind, job.originalPath, job.newPath, reloadClusters))
			{
				++count;
			}
		}
		return count;
	}

	bool SceneOperations::unlinkMissingAsset(MissingAssetKind kind, const std::string& originalAssetPath)
	{
		if (!m_ctx.services || !m_ctx.registry || m_ctx.isSimulating)
		{
			return false;
		}

		if (kind == MissingAssetKind::Cluster)
		{
			size_t count = 0;
			for (auto& c : m_ctx.services->clusters().getAll())
			{
				if (c.assetPath == originalAssetPath)
				{
					c.assetPath.clear();
					m_ctx.clusterRestData.erase(c.id);
					++count;
				}
			}
			if (count == 0)
			{
				return false;
			}
			m_ctx.isSceneDirty = true;
			m_pendingUndoSync = true;
			refreshMissingAssets(false);
			Logger::log("[SceneEditor] Unlinked " + std::to_string(count) + " cluster(s) from missing asset \"" +
						originalAssetPath + "\".");
			return true;
		}

		// CustomShape: fallback to built-in Circle and clear missing refs
		std::error_code ec;
		auto matchesMissingShapeData = [&](ShapeId shapeId) -> bool
		{
			const auto* cd = m_ctx.services->shapes().getCustomShapeData(shapeId);
			if (!cd || cd->filePath.empty())
			{
				return false;
			}
			ec.clear();
			if (std::filesystem::exists(cd->filePath, ec) && !ec)
			{
				return false;
			}
			std::string keyPath =
				m_ctx.services->resources().makePortableAssetPath(cd->filePath, m_ctx.currentScenePath);
			return keyPath == originalAssetPath || cd->filePath == originalAssetPath;
		};

		if (auto shapeArr = m_ctx.registry->getComponentArray<Shape>())
		{
			for (size_t i = 0; i < shapeArr->getSize(); ++i)
			{
				Entity e = shapeArr->getEntityAtIdx(i);
				auto& s = shapeArr->getDataAtIdx(i);
				if (m_ctx.registry->isEntityAlive(e) && matchesMissingShapeData(s.distanceFieldId))
				{
					s.distanceFieldId = DefaultShapes::Circle;
					m_ctx.registry->setComponentDirty(s);
				}
			}
		}
		if (auto uiShapeArr = m_ctx.registry->getComponentArray<UIShape>())
		{
			for (size_t i = 0; i < uiShapeArr->getSize(); ++i)
			{
				Entity e = uiShapeArr->getEntityAtIdx(i);
				auto& s = uiShapeArr->getDataAtIdx(i);
				if (m_ctx.registry->isEntityAlive(e) && matchesMissingShapeData(s.distanceFieldId))
				{
					s.distanceFieldId = DefaultShapes::Circle;
					m_ctx.registry->setComponentDirty(s);
				}
			}
		}

		m_ctx.missingShapeAssetRefs.erase(std::remove_if(m_ctx.missingShapeAssetRefs.begin(),
														 m_ctx.missingShapeAssetRefs.end(),
														 [&originalAssetPath](const MissingShapeAssetRef& ref)
														 { return ref.assetPath == originalAssetPath; }),
										  m_ctx.missingShapeAssetRefs.end());

		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.uiRenderContext->shapesNeedUpdate = true;
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
		refreshMissingAssets(false);
		Logger::log("[SceneEditor] Cleared missing shape asset \"" + originalAssetPath + "\" (reverted to Circle).");
		return true;
	}

} // namespace WeirdEngine::Tools::SceneEd

#pragma once

#include "scene-editor/core/EditorContext.h"
#include <cstdint>
#include <string>

namespace WeirdEngine
{
	struct ClusterInstance;
}

namespace WeirdEngine::Tools::SceneEd
{
	class MaterialEditorView
	{
	public:
		static std::string getMaterialName(uint16_t id, const EditorContext& ctx);
		static bool renderMaterialSelector(const char* label, uint16_t& currentMat, const EditorContext& ctx);
		static bool renderMaterialSelector(const char* label, unsigned int& currentMat, const EditorContext& ctx);
		static ClusterEntityMaterialDefaults resolveClusterEntitySourceMaterials(const ClusterInstance& cluster,
																				 const ClusterRestData& restData,
																				 Entity entity, size_t entityIndex,
																				 Registry& registry);
		static void reassignClusterMaterial(ClusterInstance& cluster, const ClusterRestData& restData,
											uint16_t sourceMat, uint16_t targetMat, EditorContext& ctx);
		static void setClusterAllMaterials(ClusterInstance& cluster, uint16_t targetMat, EditorContext& ctx);
		static void resetClusterMaterials(ClusterInstance& cluster, const ClusterRestData& restData,
										  EditorContext& ctx);

		void renderMaterialsTab(EditorContext& ctx);
	};
} // namespace WeirdEngine::Tools::SceneEd

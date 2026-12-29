#pragma once

#include <algorithm>
#include <memory>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>
#include <weird-engine.h>

#include "imnodes.h"
#include "shape-editor/model/NodeGraph.h"
#include "shape-editor/model/NodeGraphCompiler.h"
#include "shape-editor/model/NodeGraphPresets.h"
#include "shape-editor/model/NodeGraphSerializer.h"
#include "shape-editor/model/NodeRegistry.h"
#include "shape-editor/services/AudioPreviewManager.h"
#include "shape-editor/services/EditorFileManager.h"
#include "shape-editor/services/PreviewController.h"
#include "shape-editor/ui/EditorTheme.h"
#include "shape-editor/ui/InspectorView.h"
#include "shape-editor/ui/MenuBarView.h"
#include "shape-editor/ui/NodeCanvasView.h"
#include "UndoHistory.h"
#include "UnsavedChangesPrompt.h"
#include "weird-renderer/core/Display.h"

#ifndef WEIRD_TOOLS_SHAPE_EDITOR_ONLY
#include "ToolsSession.h"
#endif

namespace WeirdEngine::Tools
{
	inline std::string g_initialShapePath;

	class ShapeEditorScene : public Scene2D
	{
	public:
		ShapeEditorScene() = default;
		~ShapeEditorScene() override = default;

	protected:
		void onStart(Registry& registry, ServiceProvider& services) override;

		void onDestroy(Registry& registry, ServiceProvider& services) override;

		void onUpdate(Registry& registry, ServiceProvider& services) override;

		void onCustomUI(Registry& registry, ServiceProvider& services) override;

	private:
		void rebuildAndSync(ServiceProvider& services);

		void resetUndoBaseline(bool dirty = false);

		void syncUndoSnapshotIfChanged();

		void markSaved();

		void applyGraphSnapshot(const nlohmann::json& snapshot);

		void undo();

		void redo();

		void confirmIfDirty(std::function<void()> action);

		void saveBeforeProceed(std::function<void()> action);

		void renderEditorUI(ServiceProvider& services);

		NodeGraph m_graph;
		ShapeEd::EditorFileManager m_fileManager;
		ShapeEd::PreviewController m_previewController;
		ShapeEd::AudioPreviewManager m_audioManager;
		ShapeEd::InspectorView m_inspectorView;

		Expr m_evaluatedExpr;
		std::string m_cachedGlslCode;
		std::string m_cachedCppCode;

		bool m_dirty = true;
		bool m_needsAutoFitZoom = true;
		bool m_hasUnsavedChanges = false;
		bool m_syncPositionsToImNodes = true;
		UnsavedChangesPrompt m_unsavedPrompt;
		UndoHistory<nlohmann::json> m_undoHistory;
		nlohmann::json m_committedGraphSnapshot;
	};
} // namespace WeirdEngine::Tools

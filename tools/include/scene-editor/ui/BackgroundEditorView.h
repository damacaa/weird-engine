#pragma once

#include "scene-editor/core/EditorContext.h"
#include <string>

namespace WeirdEngine::Tools::SceneEd
{
	class BackgroundEditorView
	{
	public:
		void renderBackgroundTab(EditorContext& ctx);
		void renderShaderEditorWindow(EditorContext& ctx);

	private:
		static const char* defaultCustomBackgroundTemplate();
		void syncBufferFromBackground(const std::string& code);
		bool renderShaderControls(EditorContext& ctx, bool expandedWindow);

		char m_shaderBuf[16384] = {};
		std::string m_lastSyncedCode;
		bool m_shaderSynced = false;
		bool m_shaderWindowOpen = false;
	};
} // namespace WeirdEngine::Tools::SceneEd

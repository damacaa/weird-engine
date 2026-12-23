#pragma once

#include <imgui.h>
#include <optional>

#include "shape-editor/model/NodeGraph.h"

namespace WeirdEngine::Tools::ShapeEd
{
	class NodeClipboard
	{
	public:
		// Copies selected ImNodes nodes (except the output node) + links fully inside the selection to the system
		// clipboard.
		static bool copySelection(const NodeGraph& graph);
		// Pastes clipboard nodes. If screenAnchor is set, the pasted group's top-left lands there; otherwise offset
		// from the copied positions. Pasted nodes become the new selection. Returns true if the graph changed.
		static bool paste(NodeGraph& graph, std::optional<ImVec2> screenAnchor);
		static bool hasSelection();
		static bool canPaste();
	};
} // namespace WeirdEngine::Tools::ShapeEd

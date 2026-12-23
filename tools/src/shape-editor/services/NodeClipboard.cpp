#include "shape-editor/services/NodeClipboard.h"

#include <algorithm>
#include <cfloat>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "imnodes.h"
#include "shape-editor/model/NodeGraphSerializer.h"
#include "shape-editor/model/NodeRegistry.h"

namespace WeirdEngine::Tools::ShapeEd
{
	namespace
	{
		constexpr const char* kClipboardKey = "weirdShapeClipboard";
		constexpr float kPasteOffset = 40.0f;

		bool readClipboard(NodeGraph& out)
		{
			const char* text = ImGui::GetClipboardText();
			if (!text || text[0] == '\0')
				return false;

			json j = json::parse(text, nullptr, false);
			if (j.is_discarded() || !j.is_object() || !j.contains(kClipboardKey))
				return false;

			return NodeGraphSerializer::deserialize(out, j) && !out.getNodes().empty();
		}
	} // namespace

	bool NodeClipboard::copySelection(const NodeGraph& graph)
	{
		int numSelected = ImNodes::NumSelectedNodes();
		if (numSelected <= 0)
			return false;

		std::vector<int> selectedIds(static_cast<size_t>(numSelected));
		ImNodes::GetSelectedNodes(selectedIds.data());

		NodeGraph sub;
		std::unordered_set<int> copiedIds;
		for (int id : selectedIds)
		{
			if (id == graph.getOutputNodeId())
				continue;

			const NodeInstance* node = graph.getNode(id);
			if (!node)
				continue;

			sub.getNodes()[id] = *node;
			copiedIds.insert(id);
		}

		if (copiedIds.empty())
			return false;

		for (const auto& link : graph.getLinks())
		{
			int startNodeId = -1;
			int endNodeId = -1;
			int pinIdx = 0;
			bool isInput = false;
			decomposePinId(link.startPinId, startNodeId, isInput, pinIdx);
			decomposePinId(link.endPinId, endNodeId, isInput, pinIdx);

			if (copiedIds.count(startNodeId) && copiedIds.count(endNodeId))
			{
				sub.getLinks().push_back(link);
			}
		}

		json j = NodeGraphSerializer::serialize(sub);
		j.erase("parameters");
		j.erase("parameterNames");
		j[kClipboardKey] = 1;
		ImGui::SetClipboardText(j.dump().c_str());
		return true;
	}

	bool NodeClipboard::paste(NodeGraph& graph, std::optional<ImVec2> screenAnchor)
	{
		NodeGraph sub;
		if (!readClipboard(sub))
			return false;

		std::vector<int> subIds;
		subIds.reserve(sub.getNodes().size());
		for (const auto& [id, node] : sub.getNodes())
		{
			subIds.push_back(id);
		}
		std::sort(subIds.begin(), subIds.end());

		std::unordered_map<int, int> idMap;
		std::vector<int> pastedOldIds;
		pastedOldIds.reserve(subIds.size());
		for (int oldId : subIds)
		{
			const NodeInstance& src = sub.getNodes().at(oldId);
			const NodeDef* def = NodeRegistry::get().findDef(src.typeId);
			if (!def || def->category == NodeCategory::Output)
				continue;

			int newId = graph.addNode(src.typeId, src.position);
			if (newId < 0)
				continue;

			if (NodeInstance* dst = graph.getNode(newId))
			{
				dst->data = src.data;
				dst->customLabel = src.customLabel;
				dst->inputFloats = src.inputFloats;
				dst->inputFloats.resize(def->inputs.size(), 0.0f);
				dst->inputVec2s = src.inputVec2s;
				dst->inputVec2s.resize(def->inputs.size(), {0.0f, 0.0f});
			}

			idMap[oldId] = newId;
			pastedOldIds.push_back(oldId);
		}

		if (idMap.empty())
			return false;

		glm::vec2 minPos(FLT_MAX, FLT_MAX);
		for (int oldId : pastedOldIds)
		{
			const glm::vec2& pos = sub.getNodes().at(oldId).position;
			minPos.x = std::min(minPos.x, pos.x);
			minPos.y = std::min(minPos.y, pos.y);
		}

		glm::vec2 offset(kPasteOffset, kPasteOffset);
		if (screenAnchor.has_value())
		{
			int probeId = idMap.at(pastedOldIds.front());
			ImNodes::SetNodeScreenSpacePos(probeId, *screenAnchor);
			ImVec2 g = ImNodes::GetNodeGridSpacePos(probeId);
			offset = glm::vec2(g.x, g.y) - minPos;
		}

		for (int oldId : pastedOldIds)
		{
			int newId = idMap.at(oldId);
			const NodeInstance& src = sub.getNodes().at(oldId);
			if (NodeInstance* dst = graph.getNode(newId))
			{
				dst->position = src.position + offset;
				ImNodes::SetNodeGridSpacePos(newId, ImVec2(dst->position.x, dst->position.y));
			}
		}

		for (const auto& link : sub.getLinks())
		{
			int startNodeId = -1;
			int endNodeId = -1;
			int startPinIdx = 0;
			int endPinIdx = 0;
			bool startIsInput = false;
			bool endIsInput = false;
			decomposePinId(link.startPinId, startNodeId, startIsInput, startPinIdx);
			decomposePinId(link.endPinId, endNodeId, endIsInput, endPinIdx);

			auto startIt = idMap.find(startNodeId);
			auto endIt = idMap.find(endNodeId);
			if (startIt != idMap.end() && endIt != idMap.end())
			{
				graph.addLink(makePinId(startIt->second, false, startPinIdx),
							  makePinId(endIt->second, true, endPinIdx));
			}
		}

		ImNodes::ClearNodeSelection();
		ImNodes::ClearLinkSelection();
		for (int oldId : pastedOldIds)
		{
			ImNodes::SelectNode(idMap.at(oldId));
		}

		return true;
	}

	bool NodeClipboard::hasSelection()
	{
		return ImNodes::NumSelectedNodes() > 0;
	}

	bool NodeClipboard::canPaste()
	{
		NodeGraph sub;
		return readClipboard(sub);
	}
} // namespace WeirdEngine::Tools::ShapeEd

#include "shared/ShapeEditorUtils.h"
#include <map>

namespace WeirdEngine::Tools::Shared
{
	const char* getDefaultShapeParamLabel(ShapeId shapeId, int paramIdx)
	{
		if (paramIdx < 0 || paramIdx >= 8)
		{
			return nullptr;
		}
		static const std::unordered_map<ShapeId, std::array<const char*, 8>> s_labels = {
			{DefaultShapes::Circle, {"Pos X", "Pos Y", "Radius", "Outline Thickness"}},
			{DefaultShapes::Box, {"Pos X", "Pos Y", "Size X", "Size Y", "Radius", "Angle (rad)", "Outline Thickness"}},
			{DefaultShapes::Triangle,
			 {"Pos X", "Pos Y", "Width", "Height", "Radius", "Angle (rad)", "Outline Thickness"}},
			{DefaultShapes::Line, {"Start X", "Start Y", "End X", "End Y", "Width", "Outline Thickness"}},
			{DefaultShapes::Ramp, {"Pos X", "Pos Y", "Width", "Height", "Skew", "Angle (rad)", "Outline Thickness"}},
			{DefaultShapes::SineWave, {"Amplitude", "Period", "Speed", "Offset", "Outline Thickness"}},
			{DefaultShapes::Star, {"Pos X", "Pos Y", "Radius", "Displace", "Points", "Speed", "Outline Thickness"}},
		};
		auto it = s_labels.find(shapeId);
		return (it != s_labels.end()) ? it->second[static_cast<size_t>(paramIdx)] : nullptr;
	}

	std::string getShapeParamLabel(const Shape& s, const ShapeService& shapes, int paramIdx)
	{
		if (const char* builtinLabel = getDefaultShapeParamLabel(s.distanceFieldId, paramIdx))
		{
			return builtinLabel;
		}
		if (const auto* customData = shapes.getCustomShapeData(s.distanceFieldId))
		{
			if (paramIdx >= 0 && paramIdx < 8 && !customData->parameterNames[paramIdx].empty())
			{
				return customData->parameterNames[paramIdx];
			}
		}
		return "Param " + std::to_string(paramIdx);
	}

	std::string getShapeDisplayName(const Shape& s, const ShapeService& shapes)
	{
		if (const auto* customData = shapes.getCustomShapeData(s.distanceFieldId))
		{
			if (!customData->filePath.empty())
			{
				return std::filesystem::path(customData->filePath).stem().string();
			}
			return "CustomShape";
		}
		if (const char* builtinName = BuiltinShapes::toName(s.distanceFieldId))
		{
			return builtinName;
		}
		return "Shape";
	}

	std::string getMaterialName(uint16_t id, const Material2DService& materials)
	{
		if (id >= 16)
			id = 15;
		const auto& mat = materials.get(id);
		if (!mat.name.empty())
			return "[" + std::to_string(id) + "] " + mat.name;
		return "Material " + std::to_string(id);
	}

	bool renderMaterialSelector(const char* label, uint16_t& currentMat, const Material2DService& materials)
	{
		bool changed = false;
		uint16_t safeId = currentMat < 16 ? currentMat : 15;
		const auto& curMat = materials.get(safeId);

		ImGui::PushID(label);
		ImGui::ColorButton("##cur_swatch", ImVec4(curMat.color.r, curMat.color.g, curMat.color.b, curMat.color.a),
						   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(18.0f, 18.0f));
		ImGui::SameLine();

		std::string comboPreview = getMaterialName(safeId, materials);
		if (ImGui::BeginCombo(label, comboPreview.c_str()))
		{
			for (int i = 0; i < 16; ++i)
			{
				ImGui::PushID(i);
				const auto& m = materials.get(static_cast<uint16_t>(i));
				ImGui::ColorButton("##combo_swatch", ImVec4(m.color.r, m.color.g, m.color.b, m.color.a),
								   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
								   ImVec2(14.0f, 14.0f));
				ImGui::SameLine();
				bool isSel = (safeId == static_cast<uint16_t>(i));
				if (ImGui::Selectable(getMaterialName(static_cast<uint16_t>(i), materials).c_str(), isSel))
				{
					currentMat = static_cast<uint16_t>(i);
					changed = true;
				}
				if (isSel)
				{
					ImGui::SetItemDefaultFocus();
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		ImGui::PopID();
		return changed;
	}

	bool renderMaterialSelector(const char* label, unsigned int& currentMat, const Material2DService& materials)
	{
		uint16_t m = static_cast<uint16_t>(currentMat);
		if (renderMaterialSelector(label, m, materials))
		{
			currentMat = static_cast<unsigned int>(m);
			return true;
		}
		return false;
	}

	void initDefaultShapeParameters(Shape& s, ShapeId shapeType, vec2 pos)
	{
		std::fill(std::begin(s.parameters), std::end(s.parameters), 0.0f);
		if (shapeType == DefaultShapes::Circle)
		{
			s.parameters[DefaultShapes::Circle::PosX] = pos.x;
			s.parameters[DefaultShapes::Circle::PosY] = pos.y;
			s.parameters[DefaultShapes::Circle::Radius] = 1.5f;
		}
		else if (shapeType == DefaultShapes::Box)
		{
			s.parameters[DefaultShapes::Box::PosX] = pos.x;
			s.parameters[DefaultShapes::Box::PosY] = pos.y;
			s.parameters[DefaultShapes::Box::SizeX] = 2.0f;
			s.parameters[DefaultShapes::Box::SizeY] = 1.0f;
		}
		else if (shapeType == DefaultShapes::Triangle)
		{
			s.parameters[DefaultShapes::Triangle::PosX] = pos.x;
			s.parameters[DefaultShapes::Triangle::PosY] = pos.y;
			s.parameters[DefaultShapes::Triangle::Width] = 2.0f;
			s.parameters[DefaultShapes::Triangle::Height] = 2.0f;
		}
		else if (shapeType == DefaultShapes::Line)
		{
			s.parameters[DefaultShapes::Line::StartX] = pos.x - 1.5f;
			s.parameters[DefaultShapes::Line::StartY] = pos.y;
			s.parameters[DefaultShapes::Line::EndX] = pos.x + 1.5f;
			s.parameters[DefaultShapes::Line::EndY] = pos.y;
			s.parameters[DefaultShapes::Line::Width] = 0.15f;
		}
		else if (shapeType == DefaultShapes::Ramp)
		{
			s.parameters[DefaultShapes::Ramp::PosX] = pos.x;
			s.parameters[DefaultShapes::Ramp::PosY] = pos.y;
			s.parameters[DefaultShapes::Ramp::Width] = 3.0f;
			s.parameters[DefaultShapes::Ramp::Height] = 1.5f;
			s.parameters[DefaultShapes::Ramp::Skew] = 0.5f;
		}
		else if (shapeType == DefaultShapes::Star)
		{
			s.parameters[DefaultShapes::Star::PosX] = pos.x;
			s.parameters[DefaultShapes::Star::PosY] = pos.y;
			s.parameters[DefaultShapes::Star::Radius] = 1.5f;
			s.parameters[DefaultShapes::Star::Displacement] = 0.5f;
			s.parameters[DefaultShapes::Star::Points] = 5.0f;
			s.parameters[DefaultShapes::Star::Speed] = 0.0f;
		}
		else if (shapeType == DefaultShapes::SineWave)
		{
			s.parameters[DefaultShapes::SineWave::Amplitude] = 1.0f;
			s.parameters[DefaultShapes::SineWave::Period] = 1.0f;
			s.parameters[DefaultShapes::SineWave::Speed] = 0.0f;
			s.parameters[DefaultShapes::SineWave::Offset] = pos.y;
		}
		else
		{
			s.parameters[0] = pos.x;
			s.parameters[1] = pos.y;
		}
	}

	std::vector<Entity> getShapesInLayer(Registry& reg, uint16_t layer, Entity ignoreCamera,
										 const SerializationService* ser)
	{
		std::vector<Entity> result;
		auto shapeArray = reg.getComponentArray<Shape>();
		if (!shapeArray)
		{
			return result;
		}

		struct Entry
		{
			Entity entity;
			int32_t order;
			size_t compIdx;
		};
		std::vector<Entry> entries;
		entries.reserve(shapeArray->getSize());

		for (size_t i = 0; i < shapeArray->getSize(); ++i)
		{
			Entity e = shapeArray->getEntityAtIdx(i);
			if (e == ignoreCamera || !reg.isEntityAlive(e) || (ser && ser->isBlacklisted(e)))
			{
				continue;
			}
			const auto& s = shapeArray->getDataAtIdx(i);
			if (s.layer == layer)
			{
				entries.push_back({e, s.order, i});
			}
		}

		std::sort(entries.begin(), entries.end(),
				  [](const Entry& a, const Entry& b)
				  {
					  if (a.order != b.order)
						  return a.order < b.order;
					  return a.compIdx < b.compIdx;
				  });

		result.reserve(entries.size());
		for (const auto& entry : entries)
		{
			result.push_back(entry.entity);
		}
		return result;
	}

	std::vector<uint16_t> getUsedShapeLayers(Registry& reg, Entity ignoreCamera, const SerializationService* ser)
	{
		std::vector<uint16_t> layers;
		auto shapeArray = reg.getComponentArray<Shape>();
		if (!shapeArray)
		{
			return layers;
		}

		for (size_t i = 0; i < shapeArray->getSize(); ++i)
		{
			Entity e = shapeArray->getEntityAtIdx(i);
			if (e == ignoreCamera || !reg.isEntityAlive(e) || (ser && ser->isBlacklisted(e)))
			{
				continue;
			}
			layers.push_back(shapeArray->getDataAtIdx(i).layer);
		}

		std::sort(layers.begin(), layers.end());
		layers.erase(std::unique(layers.begin(), layers.end()), layers.end());
		return layers;
	}

	void normalizeLayerOrders(Registry& reg, uint16_t layer, Entity ignoreCamera, const SerializationService* ser,
							  const std::function<void(Entity, uint32_t)>& onOverride)
	{
		auto shapes = getShapesInLayer(reg, layer, ignoreCamera, ser);
		for (size_t i = 0; i < shapes.size(); ++i)
		{
			auto& s = reg.getComponent<Shape>(shapes[i]);
			const int32_t expected = static_cast<int32_t>(i);
			if (s.order != expected)
			{
				s.order = expected;
				reg.setComponentDirty(s);
				if (onOverride)
				{
					onOverride(shapes[i], ClusterOverrideFlag::ShapeOrder);
				}
			}
		}
	}

	bool setShapeLayer(Registry& reg, Entity e, uint16_t newLayer, Entity ignoreCamera, const SerializationService* ser,
					   const std::function<void(Entity, uint32_t)>& onOverride)
	{
		if (!reg.isEntityAlive(e) || !reg.hasComponent<Shape>(e))
		{
			return false;
		}

		auto& s = reg.getComponent<Shape>(e);
		if (s.layer == newLayer)
		{
			return false;
		}

		const uint16_t oldLayer = s.layer;
		auto targetShapes = getShapesInLayer(reg, newLayer, ignoreCamera, ser);
		int32_t maxOrder = -1;
		for (Entity other : targetShapes)
		{
			maxOrder = (std::max)(maxOrder, reg.getComponent<Shape>(other).order);
		}

		s.layer = newLayer;
		s.order = maxOrder + 1;
		reg.setComponentDirty(s);
		if (onOverride)
		{
			onOverride(e, ClusterOverrideFlag::ShapeLayer | ClusterOverrideFlag::ShapeOrder);
		}

		normalizeLayerOrders(reg, oldLayer, ignoreCamera, ser, onOverride);
		normalizeLayerOrders(reg, newLayer, ignoreCamera, ser, onOverride);
		return true;
	}

	bool moveShapeOrderInLayer(Registry& reg, Entity e, int delta, Entity ignoreCamera, const SerializationService* ser,
							   const std::function<void(Entity, uint32_t)>& onOverride)
	{
		if (delta == 0 || !reg.isEntityAlive(e) || !reg.hasComponent<Shape>(e))
		{
			return false;
		}

		const uint16_t layer = reg.getComponent<Shape>(e).layer;
		auto shapes = getShapesInLayer(reg, layer, ignoreCamera, ser);
		auto it = std::find(shapes.begin(), shapes.end(), e);
		if (it == shapes.end() || shapes.size() <= 1)
		{
			return false;
		}

		const int curIdx = static_cast<int>(it - shapes.begin());
		const int newIdx = std::clamp(curIdx + delta, 0, static_cast<int>(shapes.size()) - 1);
		if (newIdx == curIdx)
		{
			return false;
		}

		shapes.erase(shapes.begin() + curIdx);
		shapes.insert(shapes.begin() + newIdx, e);

		for (size_t i = 0; i < shapes.size(); ++i)
		{
			auto& s = reg.getComponent<Shape>(shapes[i]);
			s.order = static_cast<int32_t>(i);
			reg.setComponentDirty(s);
			if (onOverride)
			{
				onOverride(shapes[i], ClusterOverrideFlag::ShapeOrder);
			}
		}
		return true;
	}

	bool moveShapeToLayerEdge(Registry& reg, Entity e, bool toEnd, Entity ignoreCamera, const SerializationService* ser,
							  const std::function<void(Entity, uint32_t)>& onOverride)
	{
		if (!reg.isEntityAlive(e) || !reg.hasComponent<Shape>(e))
		{
			return false;
		}

		const uint16_t layer = reg.getComponent<Shape>(e).layer;
		auto shapes = getShapesInLayer(reg, layer, ignoreCamera, ser);
		auto it = std::find(shapes.begin(), shapes.end(), e);
		if (it == shapes.end() || shapes.size() <= 1)
		{
			return false;
		}

		const size_t curIdx = static_cast<size_t>(it - shapes.begin());
		const size_t targetIdx = toEnd ? (shapes.size() - 1) : 0;
		if (curIdx == targetIdx)
		{
			return false;
		}

		shapes.erase(shapes.begin() + static_cast<ptrdiff_t>(curIdx));
		shapes.insert(shapes.begin() + static_cast<ptrdiff_t>(targetIdx), e);

		for (size_t i = 0; i < shapes.size(); ++i)
		{
			auto& s = reg.getComponent<Shape>(shapes[i]);
			s.order = static_cast<int32_t>(i);
			reg.setComponentDirty(s);
			if (onOverride)
			{
				onOverride(shapes[i], ClusterOverrideFlag::ShapeOrder);
			}
		}
		return true;
	}

	std::string toLowerAscii(std::string s)
	{
		for (char& c : s)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	void findCustomShapePositionIndices(const CustomShapeData& customData, int& outPosXIdx, int& outPosYIdx,
										bool& outHasNamedParams)
	{
		outPosXIdx = -1;
		outPosYIdx = -1;
		outHasNamedParams = false;
		for (int p = 0; p < 8; ++p)
		{
			std::string nameLower = toLowerAscii(customData.parameterNames[p]);
			if (!nameLower.empty())
			{
				outHasNamedParams = true;
			}
			if (outPosXIdx == -1 && (nameLower == "posx" || nameLower == "pos x" || nameLower == "pos_x" ||
									 nameLower == "x" || nameLower == "centerx"))
			{
				outPosXIdx = p;
			}
			else if (outPosYIdx == -1 && (nameLower == "posy" || nameLower == "pos y" || nameLower == "pos_y" ||
										  nameLower == "y" || nameLower == "centery"))
			{
				outPosYIdx = p;
			}
		}
	}

	int findCustomShapeAngleIndex(const CustomShapeData& customData)
	{
		for (int p = 0; p < 8; ++p)
		{
			const std::string nameLower = toLowerAscii(customData.parameterNames[p]);
			if (nameLower == "angle" || nameLower == "rot" || nameLower == "rotation")
			{
				return p;
			}
		}
		return -1;
	}

	void offsetShapeParameters(Shape& s, ShapeService& shapeSvc, vec2 deltaOffset)
	{
		if (s.distanceFieldId == DefaultShapes::Line)
		{
			s.parameters[DefaultShapes::Line::StartX] += deltaOffset.x;
			s.parameters[DefaultShapes::Line::StartY] += deltaOffset.y;
			s.parameters[DefaultShapes::Line::EndX] += deltaOffset.x;
			s.parameters[DefaultShapes::Line::EndY] += deltaOffset.y;
			return;
		}
		if (s.distanceFieldId == DefaultShapes::SineWave)
		{
			s.parameters[DefaultShapes::SineWave::Offset] += deltaOffset.y;
			return;
		}
		if (const auto* customData = shapeSvc.getCustomShapeData(s.distanceFieldId))
		{
			int posXIdx = -1;
			int posYIdx = -1;
			bool hasNamed = false;
			findCustomShapePositionIndices(*customData, posXIdx, posYIdx, hasNamed);
			if (posXIdx != -1 && posYIdx != -1)
			{
				s.parameters[posXIdx] += deltaOffset.x;
				s.parameters[posYIdx] += deltaOffset.y;
				return;
			}
			if (hasNamed)
			{
				return;
			}
		}
		s.parameters[0] += deltaOffset.x;
		s.parameters[1] += deltaOffset.y;
	}

	bool areShapePositionParamsBound(const Shape& s, const ShapeParamBindings& bindings, const ShapeService& shapeSvc)
	{
		if (s.distanceFieldId == DefaultShapes::Line)
		{
			return bindings.isSlotBound(DefaultShapes::Line::StartX) &&
				   bindings.isSlotBound(DefaultShapes::Line::StartY) &&
				   bindings.isSlotBound(DefaultShapes::Line::EndX) && bindings.isSlotBound(DefaultShapes::Line::EndY);
		}
		if (s.distanceFieldId == DefaultShapes::SineWave)
		{
			return bindings.isSlotBound(DefaultShapes::SineWave::Offset);
		}
		if (const auto* customData = shapeSvc.getCustomShapeData(s.distanceFieldId))
		{
			int posXIdx = -1;
			int posYIdx = -1;
			bool hasNamed = false;
			findCustomShapePositionIndices(*customData, posXIdx, posYIdx, hasNamed);
			if (posXIdx != -1 && posYIdx != -1)
			{
				return bindings.isSlotBound(static_cast<size_t>(posXIdx)) &&
					   bindings.isSlotBound(static_cast<size_t>(posYIdx));
			}
			if (hasNamed)
			{
				return false;
			}
		}
		return bindings.isSlotBound(0) && bindings.isSlotBound(1);
	}

	std::vector<CustomShapeMenuEntry> collectProjectCustomShapes(const std::string& projectRoot)
	{
		std::vector<CustomShapeMenuEntry> entries;
		if (projectRoot.empty())
		{
			return entries;
		}
		std::filesystem::path assetsDir = std::filesystem::path(projectRoot) / "assets";
		std::error_code ec;
		if (!std::filesystem::exists(assetsDir, ec) || !std::filesystem::is_directory(assetsDir, ec))
		{
			return entries;
		}
		for (const auto& entry : std::filesystem::recursive_directory_iterator(assetsDir, ec))
		{
			if (ec || !entry.is_regular_file())
			{
				continue;
			}
			if (entry.path().extension() != ".weirdshape")
			{
				continue;
			}
			std::string rel = std::filesystem::relative(entry.path(), assetsDir, ec).generic_string();
			entries.push_back({!rel.empty() ? rel : entry.path().filename().string(), entry.path().string()});
		}
		std::sort(entries.begin(), entries.end(),
				  [](const CustomShapeMenuEntry& a, const CustomShapeMenuEntry& b) { return a.label < b.label; });
		return entries;
	}

	const std::vector<std::pair<const char*, ShapeId>>& getBuiltin2DPrimitives()
	{
		static const std::vector<std::pair<const char*, ShapeId>> kPrimitives = {
			{"Circle", DefaultShapes::Circle}, {"Box", DefaultShapes::Box},	  {"Triangle", DefaultShapes::Triangle},
			{"Line", DefaultShapes::Line},	   {"Ramp", DefaultShapes::Ramp}, {"SineWave", DefaultShapes::SineWave},
			{"Star", DefaultShapes::Star},
		};
		return kPrimitives;
	}

	void renderPrimitivesSubmenu(const std::function<void(ShapeId)>& onSpawnPrimitive)
	{
		if (ImGui::BeginMenu("Primitives"))
		{
			for (const auto& [name, id] : getBuiltin2DPrimitives())
			{
				if (ImGui::MenuItem(name) && onSpawnPrimitive)
				{
					onSpawnPrimitive(id);
				}
			}
			ImGui::EndMenu();
		}
	}

	void renderHierarchicalAssetMenuItems(const std::vector<CustomShapeMenuEntry>& entries,
										  const std::function<void(const std::string&)>& onSelect,
										  const char* emptyLabel)
	{
		if (entries.empty())
		{
			ImGui::TextDisabled("%s", emptyLabel ? emptyLabel : "No items");
			return;
		}

		struct MenuFolderNode
		{
			std::map<std::string, MenuFolderNode> subfolders;
			std::vector<std::pair<std::string, std::string>> files; // (leafName, fullPath)
		};

		MenuFolderNode root;
		for (const auto& entry : entries)
		{
			std::string clean = entry.label;
			std::replace(clean.begin(), clean.end(), '\\', '/');

			MenuFolderNode* current = &root;
			size_t start = 0;
			while (true)
			{
				const size_t slash = clean.find('/', start);
				if (slash == std::string::npos)
				{
					std::string leaf = clean.substr(start);
					if (leaf.empty())
					{
						leaf = entry.label;
					}
					current->files.emplace_back(std::move(leaf), entry.fullPath);
					break;
				}
				const std::string segment = clean.substr(start, slash - start);
				if (!segment.empty())
				{
					current = &current->subfolders[segment];
				}
				start = slash + 1;
			}
		}

		std::function<void(MenuFolderNode&)> renderNode = [&](MenuFolderNode& node)
		{
			for (auto& [folderName, child] : node.subfolders)
			{
				if (ImGui::BeginMenu(folderName.c_str()))
				{
					renderNode(child);
					ImGui::EndMenu();
				}
			}

			std::sort(node.files.begin(), node.files.end(),
					  [](const auto& a, const auto& b) { return toLowerAscii(a.first) < toLowerAscii(b.first); });

			for (const auto& [leafName, fullPath] : node.files)
			{
				if (ImGui::MenuItem(leafName.c_str()) && onSelect)
				{
					onSelect(fullPath);
				}
			}
		};

		renderNode(root);
	}

	void renderHierarchicalAssetTreeItems(const std::vector<CustomShapeMenuEntry>& entries,
										  const std::string& selectedPath,
										  const std::function<void(const std::string&)>& onSelect,
										  const char* emptyLabel)
	{
		if (entries.empty())
		{
			ImGui::TextDisabled("%s", emptyLabel ? emptyLabel : "No items");
			return;
		}

		struct TreeFolderNode
		{
			std::map<std::string, TreeFolderNode> subfolders;
			std::vector<std::pair<std::string, std::string>> files; // (leafName, fullPath)
		};

		TreeFolderNode root;
		for (const auto& entry : entries)
		{
			std::string clean = entry.label;
			std::replace(clean.begin(), clean.end(), '\\', '/');

			TreeFolderNode* current = &root;
			size_t start = 0;
			while (true)
			{
				const size_t slash = clean.find('/', start);
				if (slash == std::string::npos)
				{
					std::string leaf = clean.substr(start);
					if (leaf.empty())
					{
						leaf = entry.label;
					}
					current->files.emplace_back(std::move(leaf), entry.fullPath);
					break;
				}
				const std::string segment = clean.substr(start, slash - start);
				if (!segment.empty())
				{
					current = &current->subfolders[segment];
				}
				start = slash + 1;
			}
		}

		std::function<void(TreeFolderNode&)> renderNode = [&](TreeFolderNode& node)
		{
			for (auto& [folderName, child] : node.subfolders)
			{
				if (ImGui::TreeNode(folderName.c_str()))
				{
					renderNode(child);
					ImGui::TreePop();
				}
			}

			std::sort(node.files.begin(), node.files.end(),
					  [](const auto& a, const auto& b) { return toLowerAscii(a.first) < toLowerAscii(b.first); });

			for (const auto& [leafName, fullPath] : node.files)
			{
				const bool isSelected = (!selectedPath.empty() && fullPath == selectedPath);
				if (ImGui::Selectable(leafName.c_str(), isSelected) && onSelect)
				{
					onSelect(fullPath);
				}
			}
		};

		renderNode(root);
	}

	void renderCustomShapesSubmenu(const std::vector<CustomShapeMenuEntry>& entries,
								   const std::function<void(const std::string&)>& onSpawnCustomShape,
								   const std::function<void()>& onBrowse)
	{
		if (ImGui::BeginMenu("Custom Shapes"))
		{
			renderHierarchicalAssetMenuItems(entries, onSpawnCustomShape, "No custom shape assets in project");
			if (onBrowse)
			{
				if (!entries.empty())
				{
					ImGui::Separator();
				}
				if (ImGui::MenuItem("Browse..."))
				{
					onBrowse();
				}
			}
			ImGui::EndMenu();
		}
	}

	void renderShapeCreationMenuItems(vec2 spawnPos, const std::vector<CustomShapeMenuEntry>& customShapes,
									  const std::function<void(ShapeId)>& onSpawnPrimitive,
									  const std::function<void(const std::string&)>& onSpawnCustomShape,
									  const std::function<void()>& onBrowse,
									  const std::function<void()>& onExtraCreateItems)
	{
		ImGui::TextDisabled("Create at (%.2f, %.2f)", spawnPos.x, spawnPos.y);
		ImGui::Separator();
		renderPrimitivesSubmenu(onSpawnPrimitive);
		if (onExtraCreateItems)
		{
			onExtraCreateItems();
		}
		renderCustomShapesSubmenu(customShapes, onSpawnCustomShape, onBrowse);
	}

	bool drawShape2DOutline(ImDrawList* dl, const Shape& s, const Transform& cam, float winH, float clipMinX,
							float clipMaxX, float timeNow, ImU32 color, float thickness, bool drawLineEndpointDots,
							bool dashed)
	{
		auto toImGui = [&](vec2 worldPos) -> ImVec2 { return worldToImGuiScreen(cam, winH, worldPos); };

		switch (s.distanceFieldId)
		{
			case DefaultShapes::Circle:
			{
				const vec2 c(s.parameters[DefaultShapes::Circle::PosX], s.parameters[DefaultShapes::Circle::PosY]);
				const float extra = (std::max)(0.0f, s.parameters[DefaultShapes::Circle::OutlineThickness]);
				const float r = std::abs(s.parameters[DefaultShapes::Circle::Radius]) + extra;
				const ImVec2 centerPx = toImGui(c);
				const ImVec2 edgePx = toImGui(c + vec2(r, 0.0f));
				const float radPx = (std::max)(2.0f, std::abs(edgePx.x - centerPx.x));
				if (dashed)
				{
					drawDottedCircle(dl, centerPx, radPx + 2.0f, color, thickness);
				}
				else
				{
					dl->AddCircle(centerPx, radPx + 2.0f, color, 0, thickness);
				}
				return true;
			}
			case DefaultShapes::Box:
			{
				const vec2 c(s.parameters[DefaultShapes::Box::PosX], s.parameters[DefaultShapes::Box::PosY]);
				const vec2 halfSize(s.parameters[DefaultShapes::Box::SizeX], s.parameters[DefaultShapes::Box::SizeY]);
				const float cornerR = s.parameters[DefaultShapes::Box::Radius];
				const float angle = s.parameters[DefaultShapes::Box::Angle];
				const float outline = (std::max)(0.0f, s.parameters[DefaultShapes::Box::OutlineThickness]);
				drawRotatedRoundedBoxOutline(dl, toImGui, c, halfSize + vec2(outline), angle, cornerR + outline, color,
											 thickness, dashed);
				return true;
			}
			case DefaultShapes::Triangle:
			{
				const vec2 c(s.parameters[DefaultShapes::Triangle::PosX], s.parameters[DefaultShapes::Triangle::PosY]);
				const float w = s.parameters[DefaultShapes::Triangle::Width];
				const float h = s.parameters[DefaultShapes::Triangle::Height];
				const float angle = s.parameters[DefaultShapes::Triangle::Angle];
				const float expand = (std::max)(0.0f, s.parameters[DefaultShapes::Triangle::OutlineThickness]);
				const float hSign = (h >= 0.0f) ? 1.0f : -1.0f;
				const float hw = std::abs(w) * 0.5f + expand;
				const float bot = -h / 3.0f - hSign * expand * 0.85f;
				const float top = (2.0f * h) / 3.0f + hSign * expand * 1.15f;
				const std::array<vec2, 3> verts = {vec2(-hw, bot), vec2(hw, bot), vec2(0.0f, top)};
				drawRotatedPolygonOutline(dl, toImGui, c, verts, angle, color, thickness, dashed);
				return true;
			}
			case DefaultShapes::Ramp:
			{
				const vec2 c(s.parameters[DefaultShapes::Ramp::PosX], s.parameters[DefaultShapes::Ramp::PosY]);
				const float wi = s.parameters[DefaultShapes::Ramp::Width];
				const float he = s.parameters[DefaultShapes::Ramp::Height];
				const float sk = s.parameters[DefaultShapes::Ramp::Skew];
				const float angle = s.parameters[DefaultShapes::Ramp::Angle];
				const std::array<vec2, 4> verts = {
					vec2(-wi, -sk - he),
					vec2(wi, sk - he),
					vec2(wi, sk + he),
					vec2(-wi, -sk + he),
				};
				drawRotatedPolygonOutline(dl, toImGui, c, verts, angle, color, thickness, dashed);
				return true;
			}
			case DefaultShapes::Line:
			{
				const ImVec2 p0 =
					toImGui(vec2(s.parameters[DefaultShapes::Line::StartX], s.parameters[DefaultShapes::Line::StartY]));
				const ImVec2 p1 =
					toImGui(vec2(s.parameters[DefaultShapes::Line::EndX], s.parameters[DefaultShapes::Line::EndY]));
				if (dashed)
				{
					const ImVec2 linePts[2] = {p0, p1};
					drawDottedPolyline(dl, linePts, 2, false, color, thickness + 0.5f);
				}
				else
				{
					dl->AddLine(p0, p1, color, thickness + 0.5f);
				}
				if (drawLineEndpointDots)
				{
					dl->AddCircleFilled(p0, 3.5f, color);
					dl->AddCircleFilled(p1, 3.5f, color);
				}
				return true;
			}
			case DefaultShapes::SineWave:
			{
				const float yOffset = s.parameters[DefaultShapes::SineWave::Offset];
				const ImVec2 pCenter = toImGui(vec2(cam.position.x, yOffset));
				if (dashed)
				{
					const ImVec2 linePts[2] = {ImVec2(clipMinX, pCenter.y), ImVec2(clipMaxX, pCenter.y)};
					drawDottedPolyline(dl, linePts, 2, false, color, thickness);
				}
				else
				{
					dl->AddLine(ImVec2(clipMinX, pCenter.y), ImVec2(clipMaxX, pCenter.y), color, thickness);
				}
				return true;
			}
			case DefaultShapes::Star:
			{
				const vec2 c(s.parameters[DefaultShapes::Star::PosX], s.parameters[DefaultShapes::Star::PosY]);
				const float r = s.parameters[DefaultShapes::Star::Radius];
				const float disp = s.parameters[DefaultShapes::Star::Displacement];
				const float points = s.parameters[DefaultShapes::Star::Points];
				const float speed = s.parameters[DefaultShapes::Star::Speed];
				constexpr int kStarSteps = 64;
				constexpr float kTwoPi = 6.28318530718f;
				std::array<ImVec2, kStarSteps> pts{};
				for (int i = 0; i < kStarSteps; ++i)
				{
					const float theta = kTwoPi * (static_cast<float>(i) / static_cast<float>(kStarSteps));
					const float rad = (std::max)(0.05f, r - disp * std::sin(points * theta - speed * timeNow));
					pts[i] = toImGui(c + vec2(std::cos(theta) * rad, std::sin(theta) * rad));
				}
				if (dashed)
				{
					drawDottedPolyline(dl, pts.data(), kStarSteps, true, color, thickness);
				}
				else
				{
					dl->AddPolyline(pts.data(), kStarSteps, color, ImDrawFlags_Closed, thickness);
				}
				return true;
			}
			default:
				return false;
		}
	}

} // namespace WeirdEngine::Tools::Shared

#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <imgui.h>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

#include "weird-engine/components/Transform.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/math/Default3DSDFs.h"
#include "weird-engine/services/ClusterService.h"
#include "weird-engine/services/Material2DService.h"
#include "weird-engine/services/SerializationService.h"
#include "weird-engine/services/ShapeService.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-engine/vec.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/components/Shape.h"

namespace WeirdEngine::Tools::Shared
{
	inline const char* getDefaultShapeParamLabel(ShapeId shapeId, int paramIdx)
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

	inline std::string getShapeParamLabel(const Shape& s, const ShapeService& shapes, int paramIdx)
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

	inline std::string getShapeDisplayName(const Shape& s, const ShapeService& shapes)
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

	inline std::string getMaterialName(uint16_t id, const Material2DService& materials)
	{
		if (id >= 16)
			id = 15;
		const auto& mat = materials.get(id);
		if (!mat.name.empty())
			return "[" + std::to_string(id) + "] " + mat.name;
		return "Material " + std::to_string(id);
	}

	inline bool renderMaterialSelector(const char* label, uint16_t& currentMat, const Material2DService& materials)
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

	inline bool renderMaterialSelector(const char* label, unsigned int& currentMat, const Material2DService& materials)
	{
		uint16_t m = static_cast<uint16_t>(currentMat);
		if (renderMaterialSelector(label, m, materials))
		{
			currentMat = static_cast<unsigned int>(m);
			return true;
		}
		return false;
	}

	inline void initDefaultShapeParameters(Shape& s, ShapeId shapeType, vec2 pos)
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

	inline std::vector<Entity> getShapesInLayer(Registry& reg, uint16_t layer, Entity ignoreCamera,
												const SerializationService* ser = nullptr)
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

	inline std::vector<uint16_t> getUsedShapeLayers(Registry& reg, Entity ignoreCamera,
													const SerializationService* ser = nullptr)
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

	inline void normalizeLayerOrders(Registry& reg, uint16_t layer, Entity ignoreCamera,
									 const SerializationService* ser = nullptr,
									 const std::function<void(Entity, uint32_t)>& onOverride = nullptr)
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

	inline bool setShapeLayer(Registry& reg, Entity e, uint16_t newLayer, Entity ignoreCamera,
							  const SerializationService* ser = nullptr,
							  const std::function<void(Entity, uint32_t)>& onOverride = nullptr)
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

	inline bool moveShapeOrderInLayer(Registry& reg, Entity e, int delta, Entity ignoreCamera,
									  const SerializationService* ser = nullptr,
									  const std::function<void(Entity, uint32_t)>& onOverride = nullptr)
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

	inline bool moveShapeToLayerEdge(Registry& reg, Entity e, bool toEnd, Entity ignoreCamera,
									 const SerializationService* ser = nullptr,
									 const std::function<void(Entity, uint32_t)>& onOverride = nullptr)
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
	inline std::string toLowerAscii(std::string s)
	{
		for (char& c : s)
		{
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	inline void findCustomShapePositionIndices(const CustomShapeData& customData, int& outPosXIdx, int& outPosYIdx,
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

	inline void offsetShapeParameters(Shape& s, ShapeService& shapeSvc, vec2 deltaOffset)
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

	struct CustomShapeMenuEntry
	{
		std::string label;
		std::string fullPath;
	};

	inline std::vector<CustomShapeMenuEntry> collectProjectCustomShapes(const std::string& projectRoot)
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

	inline void renderPrimitivesSubmenu(const std::function<void(ShapeId)>& onSpawnPrimitive)
	{
		if (ImGui::BeginMenu("Primitives"))
		{
			static const std::pair<const char*, ShapeId> kPrimitives[] = {
				{"Circle", DefaultShapes::Circle}, {"Box", DefaultShapes::Box},	  {"Triangle", DefaultShapes::Triangle},
				{"Line", DefaultShapes::Line},	   {"Ramp", DefaultShapes::Ramp}, {"SineWave", DefaultShapes::SineWave},
				{"Star", DefaultShapes::Star},
			};
			for (const auto& [name, id] : kPrimitives)
			{
				if (ImGui::MenuItem(name) && onSpawnPrimitive)
				{
					onSpawnPrimitive(id);
				}
			}
			ImGui::EndMenu();
		}
	}

	inline void renderCustomShapesSubmenu(const std::vector<CustomShapeMenuEntry>& entries,
										  const std::function<void(const std::string&)>& onSpawnCustomShape,
										  const std::function<void()>& onBrowse = nullptr)
	{
		if (ImGui::BeginMenu("Custom Shapes"))
		{
			if (entries.empty())
			{
				ImGui::TextDisabled("No custom shape assets in project");
			}
			else
			{
				for (const auto& entry : entries)
				{
					if (ImGui::MenuItem(entry.label.c_str()) && onSpawnCustomShape)
					{
						onSpawnCustomShape(entry.fullPath);
					}
				}
			}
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

	inline void renderShapeCreationMenuItems(vec2 spawnPos, const std::vector<CustomShapeMenuEntry>& customShapes,
											 const std::function<void(ShapeId)>& onSpawnPrimitive,
											 const std::function<void(const std::string&)>& onSpawnCustomShape,
											 const std::function<void()>& onBrowse = nullptr,
											 const std::function<void()>& onExtraCreateItems = nullptr)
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

	inline ImVec2 worldToImGuiScreen(const Transform& cam, float winH, vec2 worldPos)
	{
		const vec2 screen = ECS::Camera::worldPosition2DToScreenPosition(cam, worldPos);
		return ImVec2(screen.x, winH - screen.y);
	}

	inline vec2 rotateShapeLocalToWorld(vec2 center, vec2 local, float angle)
	{
		if (angle == 0.0f)
		{
			return center + local;
		}
		const float c = std::cos(angle);
		const float s = std::sin(angle);
		return vec2(center.x + c * local.x + s * local.y, center.y - s * local.x + c * local.y);
	}

	template <typename ToImGuiFn>
	inline void drawRotatedRoundedBoxOutline(ImDrawList* dl, ToImGuiFn&& toImGui, vec2 center, vec2 halfSize,
											 float angle, float radius, ImU32 col, float thickness = 1.5f)
	{
		const float hx = std::abs(halfSize.x);
		const float hy = std::abs(halfSize.y);
		const float r = std::clamp(radius, 0.0f, (std::min)(hx, hy));

		if (r <= 1e-3f)
		{
			const vec2 local[4] = {{-hx, -hy}, {hx, -hy}, {hx, hy}, {-hx, hy}};
			std::array<ImVec2, 4> pts{};
			for (int i = 0; i < 4; ++i)
			{
				pts[i] = toImGui(rotateShapeLocalToWorld(center, local[i], angle));
			}
			dl->AddPolyline(pts.data(), 4, col, ImDrawFlags_Closed, thickness);
			return;
		}

		constexpr int kArcSteps = 4;
		std::array<ImVec2, 4 * (kArcSteps + 1)> pts{};
		const vec2 cornerCenters[4] = {
			{hx - r, hy - r},
			{-(hx - r), hy - r},
			{-(hx - r), -(hy - r)},
			{hx - r, -(hy - r)},
		};
		constexpr float kHalfPi = 1.57079632679f;
		int idx = 0;
		for (int c = 0; c < 4; ++c)
		{
			const float startA = static_cast<float>(c) * kHalfPi;
			for (int step = 0; step <= kArcSteps; ++step)
			{
				const float a = startA + (kHalfPi * static_cast<float>(step) / static_cast<float>(kArcSteps));
				const vec2 local = cornerCenters[c] + vec2(std::cos(a) * r, std::sin(a) * r);
				pts[idx++] = toImGui(rotateShapeLocalToWorld(center, local, angle));
			}
		}
		dl->AddPolyline(pts.data(), idx, col, ImDrawFlags_Closed, thickness);
	}

	template <size_t N, typename ToImGuiFn>
	inline void drawRotatedPolygonOutline(ImDrawList* dl, ToImGuiFn&& toImGui, vec2 center,
										  const std::array<vec2, N>& localVerts, float angle, ImU32 col,
										  float thickness = 1.5f)
	{
		std::array<ImVec2, N> pts{};
		for (size_t i = 0; i < N; ++i)
		{
			pts[i] = toImGui(rotateShapeLocalToWorld(center, localVerts[i], angle));
		}
		dl->AddPolyline(pts.data(), static_cast<int>(N), col, ImDrawFlags_Closed, thickness);
	}

	inline bool drawShape2DOutline(ImDrawList* dl, const Shape& s, const Transform& cam, float winH, float clipMinX,
								   float clipMaxX, float timeNow, ImU32 color, float thickness = 1.5f,
								   bool drawLineEndpointDots = true)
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
				dl->AddCircle(centerPx, radPx + 2.0f, color, 0, thickness);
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
											 thickness);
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
				drawRotatedPolygonOutline(dl, toImGui, c, verts, angle, color, thickness);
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
				drawRotatedPolygonOutline(dl, toImGui, c, verts, angle, color, thickness);
				return true;
			}
			case DefaultShapes::Line:
			{
				const ImVec2 p0 =
					toImGui(vec2(s.parameters[DefaultShapes::Line::StartX], s.parameters[DefaultShapes::Line::StartY]));
				const ImVec2 p1 =
					toImGui(vec2(s.parameters[DefaultShapes::Line::EndX], s.parameters[DefaultShapes::Line::EndY]));
				dl->AddLine(p0, p1, color, thickness + 0.5f);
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
				dl->AddLine(ImVec2(clipMinX, pCenter.y), ImVec2(clipMaxX, pCenter.y), color, thickness);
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
				dl->AddPolyline(pts.data(), kStarSteps, color, ImDrawFlags_Closed, thickness);
				return true;
			}
			default:
				return false;
		}
	}

	struct Shape2DPickResult
	{
		Entity insideEntity = INVALID_ENTITY;
		Entity edgeEntity = INVALID_ENTITY;
		float edgeDistance = 0.0f;
		Entity unboundedEntity = INVALID_ENTITY;
	};

	template <typename ForEachShapeFn>
	inline Shape2DPickResult pickShape2DAtWorld(ForEachShapeFn&& forEachShape, const ShapeService& shapes,
												vec2 worldPos, float timeNow, float edgeTol)
	{
		const auto& sdfs = shapes.getSDFs();

		auto allowsEdgeProximity = [&](const Shape& s) -> bool
		{
			if (Shape2D::getOutlineThickness(s.distanceFieldId, s.parameters) > 0.0f)
			{
				return true;
			}
			return s.distanceFieldId == DefaultShapes::Line &&
				   std::abs(s.parameters[DefaultShapes::Line::Width]) < edgeTol;
		};

		auto isLater = [](uint16_t layer, int32_t order, size_t idx, uint16_t bestLayer, int32_t bestOrder,
						  size_t bestIdx) -> bool
		{
			if (layer != bestLayer)
			{
				return layer > bestLayer;
			}
			if (order != bestOrder)
			{
				return order > bestOrder;
			}
			return idx >= bestIdx;
		};

		Shape2DPickResult result;
		result.edgeDistance = edgeTol;

		uint16_t bestInsideLayer = 0;
		int32_t bestInsideOrder = (std::numeric_limits<int32_t>::min)();
		size_t bestInsideIdx = 0;

		uint16_t bestUnboundedLayer = 0;
		int32_t bestUnboundedOrder = (std::numeric_limits<int32_t>::min)();
		size_t bestUnboundedIdx = 0;

		forEachShape(
			[&](Entity e, const Shape& s, size_t idx)
			{
				if (s.distanceFieldId >= DefaultShapes::COUNT_2D &&
					(s.distanceFieldId >= sdfs.size() || !sdfs[s.distanceFieldId]))
				{
					return;
				}

				const float dist = shapes.evaluateShape2D(s, worldPos, timeNow, 0.0f);
				if (s.distanceFieldId == DefaultShapes::SineWave)
				{
					if (dist <= 0.0f &&
						(result.unboundedEntity == INVALID_ENTITY ||
						 isLater(s.layer, s.order, idx, bestUnboundedLayer, bestUnboundedOrder, bestUnboundedIdx)))
					{
						result.unboundedEntity = e;
						bestUnboundedLayer = s.layer;
						bestUnboundedOrder = s.order;
						bestUnboundedIdx = idx;
					}
					return;
				}

				if (dist <= 0.0f)
				{
					if (result.insideEntity == INVALID_ENTITY ||
						isLater(s.layer, s.order, idx, bestInsideLayer, bestInsideOrder, bestInsideIdx))
					{
						result.insideEntity = e;
						bestInsideLayer = s.layer;
						bestInsideOrder = s.order;
						bestInsideIdx = idx;
					}
				}
				else if (dist < result.edgeDistance && allowsEdgeProximity(s))
				{
					result.edgeDistance = dist;
					result.edgeEntity = e;
				}
			});

		return result;
	}

} // namespace WeirdEngine::Tools::Shared

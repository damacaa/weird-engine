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
		bool isPointInAABB(vec2 p, vec2 boxMin, vec2 boxMax)
		{
			return p.x >= boxMin.x && p.x <= boxMax.x && p.y >= boxMin.y && p.y <= boxMax.y;
		}

		struct ClipboardClusterMemberRef
		{
			size_t clusterIdx = 0;
			size_t memberIdx = 0;
		};

		nlohmann::json serializeShapeParamBindingsEntry(
			Registry& reg, Entity owner, size_t ownerIdx, const std::unordered_map<Entity, size_t>& localEntityToIdx,
			const std::unordered_map<Entity, ClipboardClusterMemberRef>* clusterMemberMap = nullptr,
			const std::unordered_map<Entity, size_t>* standaloneEntityToIdx = nullptr)
		{
			if (!reg.hasComponent<ShapeParamBindings>(owner))
			{
				return {};
			}
			const auto& b = reg.getComponent<ShapeParamBindings>(owner);
			if (!b.hasAnyBinding())
			{
				return {};
			}

			auto writeRef = [&](nlohmann::json& sj, Entity target, const char* idxKey, const char* clusterIdxKey,
								const char* clusterMemberIdxKey, const char* standaloneIdxKey, const char* rawEntKey)
			{
				if (target == INVALID_ENTITY)
				{
					return;
				}
				if (auto it = localEntityToIdx.find(target); it != localEntityToIdx.end())
				{
					sj[idxKey] = it->second;
				}
				else if (clusterMemberMap)
				{
					if (auto itC = clusterMemberMap->find(target); itC != clusterMemberMap->end())
					{
						sj[clusterIdxKey] = itC->second.clusterIdx;
						sj[clusterMemberIdxKey] = itC->second.memberIdx;
						return;
					}
					if (standaloneEntityToIdx)
					{
						if (auto itS = standaloneEntityToIdx->find(target); itS != standaloneEntityToIdx->end())
						{
							sj[standaloneIdxKey] = itS->second;
							return;
						}
					}
					sj[rawEntKey] = target;
				}
				else if (standaloneEntityToIdx)
				{
					if (auto itS = standaloneEntityToIdx->find(target); itS != standaloneEntityToIdx->end())
					{
						sj[standaloneIdxKey] = itS->second;
						return;
					}
					sj[rawEntKey] = target;
				}
				else
				{
					sj[rawEntKey] = target;
				}
			};

			nlohmann::json slotsJson = nlohmann::json::array();
			for (size_t slot = 0; slot < ShapeParamBindings::MAX_SLOTS; ++slot)
			{
				const auto& s = b.slots[slot];
				if (s.source == ShapeParamBindingSource::None)
				{
					continue;
				}
				nlohmann::json sj = {
					{"param", slot},	  {"source", shapeParamBindingSourceToString(s.source)},
					{"offset", s.offset}, {"offsetY", s.offsetY},
					{"scale", s.scale},
				};
				writeRef(sj, s.entityA, "indexA", "clusterIndexA", "clusterMemberIndexA", "standaloneIndexA",
						 "entityA");
				if (bindingUsesEntityB(s.source))
				{
					writeRef(sj, s.entityB, "indexB", "clusterIndexB", "clusterMemberIndexB", "standaloneIndexB",
							 "entityB");
				}
				if (bindingUsesShapeParam(s.source))
				{
					sj["sourceParam"] = static_cast<int>(s.sourceParam);
				}
				slotsJson.push_back(std::move(sj));
			}

			if (slotsJson.empty())
			{
				return {};
			}
			return {{"ownerIndex", ownerIdx}, {"slots", std::move(slotsJson)}};
		}

		void deserializeShapeParamBindingsArray(Registry& reg, const nlohmann::json& bindingsArray,
												const std::vector<Entity>& localEntities,
												const std::vector<std::vector<Entity>>* spawnedClusterMembers = nullptr,
												const std::vector<Entity>* standaloneEntities = nullptr)
		{
			if (!bindingsArray.is_array())
			{
				return;
			}
			auto resolveRef = [&](const nlohmann::json& sj, ShapeParamBindingSource src, const char* idxKey,
								  const char* clusterIdxKey, const char* clusterMemberIdxKey,
								  const char* standaloneIdxKey, const char* rawEntKey, Entity& outEnt) -> bool
			{
				if (sj.contains(idxKey))
				{
					const size_t idx = sj.value(idxKey, static_cast<size_t>(-1));
					if (idx < localEntities.size() && localEntities[idx] != INVALID_ENTITY)
					{
						outEnt = localEntities[idx];
						return true;
					}
					return false;
				}
				if (sj.contains(clusterIdxKey) && sj.contains(clusterMemberIdxKey))
				{
					if (!spawnedClusterMembers)
					{
						return false;
					}
					const size_t cIdx = sj.value(clusterIdxKey, static_cast<size_t>(-1));
					const size_t mIdx = sj.value(clusterMemberIdxKey, static_cast<size_t>(-1));
					if (cIdx < spawnedClusterMembers->size() && mIdx < (*spawnedClusterMembers)[cIdx].size() &&
						(*spawnedClusterMembers)[cIdx][mIdx] != INVALID_ENTITY)
					{
						outEnt = (*spawnedClusterMembers)[cIdx][mIdx];
						return true;
					}
					return false;
				}
				if (sj.contains(standaloneIdxKey))
				{
					if (!standaloneEntities)
					{
						return false;
					}
					const size_t sIdx = sj.value(standaloneIdxKey, static_cast<size_t>(-1));
					if (sIdx < standaloneEntities->size() && (*standaloneEntities)[sIdx] != INVALID_ENTITY)
					{
						outEnt = (*standaloneEntities)[sIdx];
						return true;
					}
					return false;
				}
				if (sj.contains(rawEntKey))
				{
					const Entity rawEnt = sj[rawEntKey].get<Entity>();
					if (rawEnt == INVALID_ENTITY)
					{
						outEnt = INVALID_ENTITY;
						return true;
					}
					const bool hasReqComp = bindingUsesShapeParam(src) ? reg.hasComponent<Shape>(rawEnt)
																	   : reg.hasComponent<Transform>(rawEnt);
					if (!reg.isEntityAlive(rawEnt) || !hasReqComp)
					{
						return false;
					}
					outEnt = rawEnt;
					return true;
				}
				outEnt = INVALID_ENTITY;
				return true;
			};

			for (const auto& bj : bindingsArray)
			{
				const size_t ownerIdx = bj.value("ownerIndex", static_cast<size_t>(-1));
				if (ownerIdx >= localEntities.size() || !bj.contains("slots") || !bj["slots"].is_array())
				{
					continue;
				}
				Entity owner = localEntities[ownerIdx];
				if (owner == INVALID_ENTITY)
				{
					continue;
				}
				ShapeParamBindings comp{};
				for (const auto& sj : bj["slots"])
				{
					const int paramIdx = sj.value("param", -1);
					if (paramIdx < 0 || paramIdx >= static_cast<int>(ShapeParamBindings::MAX_SLOTS))
					{
						continue;
					}
					ShapeParamBindingSource src = ShapeParamBindingSource::None;
					if (!shapeParamBindingSourceFromString(sj.value("source", std::string{}), src) ||
						src == ShapeParamBindingSource::None)
					{
						continue;
					}

					ShapeParamBinding slot{};
					slot.source = src;
					if (!resolveRef(sj, src, "indexA", "clusterIndexA", "clusterMemberIndexA", "standaloneIndexA",
									"entityA", slot.entityA))
					{
						continue;
					}
					if (bindingUsesEntityB(src))
					{
						if (!resolveRef(sj, src, "indexB", "clusterIndexB", "clusterMemberIndexB", "standaloneIndexB",
										"entityB", slot.entityB))
						{
							continue;
						}
					}
					if (bindingUsesShapeParam(src))
					{
						const int srcParam = sj.value("sourceParam", -1);
						if (srcParam < 0 || srcParam >= static_cast<int>(ShapeParamBindings::MAX_SLOTS))
						{
							continue;
						}
						slot.sourceParam = static_cast<uint8_t>(srcParam);
					}
					slot.offset = sj.value("offset", 0.0f);
					slot.offsetY = sj.value("offsetY", 0.0f);
					slot.scale = sj.value(
						"scale", (src == ShapeParamBindingSource::MidPosX || src == ShapeParamBindingSource::MidPosY)
									 ? 0.5f
									 : 1.0f);
					comp.slots[static_cast<size_t>(paramIdx)] = slot;
				}
				if (comp.hasAnyBinding())
				{
					auto& dst = reg.hasComponent<ShapeParamBindings>(owner)
									? reg.getComponent<ShapeParamBindings>(owner)
									: reg.addComponent<ShapeParamBindings>(owner);
					dst = comp;
					reg.setComponentDirty(dst);
				}
			}
		}

		nlohmann::json serializeConstraintsBetweenEntities(Registry& reg,
														   const std::unordered_map<Entity, size_t>& entityToIdx,
														   const NameService* names = nullptr)
		{
			nlohmann::json constraintsJson = nlohmann::json::array();
			if (auto springArray = reg.getComponentArray<Spring>())
			{
				for (size_t i = 0; i < springArray->getSize(); ++i)
				{
					const auto& sp = springArray->getDataAtIdx(i);
					auto itA = entityToIdx.find(sp.entityA);
					auto itB = entityToIdx.find(sp.entityB);
					if (itA == entityToIdx.end() || itB == entityToIdx.end())
					{
						continue;
					}
					nlohmann::json entry = {
						{"kind", "spring"},			 {"indexA", itA->second},			{"indexB", itB->second},
						{"stiffness", sp.stiffness}, {"restDistance", sp.restDistance},
					};
					if (names != nullptr)
					{
						std::string cName = names->getName(springArray->getEntityAtIdx(i));
						if (!cName.empty())
						{
							entry["name"] = cName;
						}
					}
					constraintsJson.push_back(std::move(entry));
				}
			}
			if (auto dcArray = reg.getComponentArray<DistanceConstraint>())
			{
				for (size_t i = 0; i < dcArray->getSize(); ++i)
				{
					const auto& dc = dcArray->getDataAtIdx(i);
					auto itA = entityToIdx.find(dc.entityA);
					auto itB = entityToIdx.find(dc.entityB);
					if (itA == entityToIdx.end() || itB == entityToIdx.end())
					{
						continue;
					}
					nlohmann::json entry = {
						{"kind", "distanceConstraint"},
						{"indexA", itA->second},
						{"indexB", itB->second},
						{"distance", dc.distance},
					};
					if (names != nullptr)
					{
						std::string cName = names->getName(dcArray->getEntityAtIdx(i));
						if (!cName.empty())
						{
							entry["name"] = cName;
						}
					}
					constraintsJson.push_back(std::move(entry));
				}
			}
			return constraintsJson;
		}

		template <typename ShapeClass>
		nlohmann::json serializeShapeFields(const ShapeClass& s, const ShapeService& shapeSvc)
		{
			nlohmann::json sj;
			sj["combination"] = static_cast<uint16_t>(s.combination);
			sj["parameters"] = std::vector<float>(s.parameters, s.parameters + 8);
			sj["layer"] = s.layer;
			sj["order"] = s.order;
			sj["material"] = s.material;
			sj["smoothFactor"] = s.smoothFactor;
			if constexpr (std::is_same_v<ShapeClass, Shape>)
			{
				sj["hasCollisions"] = s.hasCollisions;
			}
			if (const auto* customData = shapeSvc.getCustomShapeData(s.distanceFieldId))
			{
				sj["assetPath"] = customData->filePath;
			}
			else if (const char* builtinName = BuiltinShapes::toName(s.distanceFieldId))
			{
				sj["type"] = builtinName;
			}
			return sj;
		}

		template <typename TextClass> nlohmann::json serializeTextFields(const TextClass& t)
		{
			nlohmann::json tj;
			tj["text"] = std::string(t.text.data);
			tj["material"] = t.material;
			tj["width"] = t.width;
			tj["height"] = t.height;
			tj["verticalAlignment"] = static_cast<int>(t.verticalAlignment);
			tj["horizontalAlignment"] = static_cast<int>(t.horizontalAlignment);
			return tj;
		}

		nlohmann::json serializeEntityComponents(Registry& reg, ShapeService& shapeSvc, Entity e)
		{
			nlohmann::json comps = nlohmann::json::object();

			if (reg.hasComponent<Transform>(e))
			{
				const auto& t = reg.getComponent<Transform>(e);
				comps["transform"] = {
					{"position", {t.position.x, t.position.y, t.position.z}},
					{"rotation", {t.rotation.x, t.rotation.y, t.rotation.z}},
					{"scale", {t.scale.x, t.scale.y, t.scale.z}},
				};
			}
			if (reg.hasComponent<Shape>(e))
			{
				comps["shape"] = serializeShapeFields(reg.getComponent<Shape>(e), shapeSvc);
			}
			if (reg.hasComponent<UIShape>(e))
			{
				comps["uiShape"] = serializeShapeFields(reg.getComponent<UIShape>(e), shapeSvc);
			}
			if (reg.hasComponent<Dot>(e))
			{
				const auto& d = reg.getComponent<Dot>(e);
				comps["dot"] = {{"isStatic", d.isStatic}, {"materialId", d.materialId}};
			}
			if (reg.hasComponent<RigidBody2D>(e))
			{
				const auto& rb = reg.getComponent<RigidBody2D>(e);
				comps["rigidBody2D"] = {
					{"mass", rb.mass},
					{"type", static_cast<uint8_t>(rb.type)},
					{"isFixed", rb.isFixed},
					{"enableCollision", rb.enableCollision},
					{"enableShapeCollision", rb.enableShapeCollision},
				};
			}
			if (reg.hasComponent<TextRenderer>(e))
			{
				comps["textRenderer"] = serializeTextFields(reg.getComponent<TextRenderer>(e));
			}
			if (reg.hasComponent<UITextRenderer>(e))
			{
				comps["uiTextRenderer"] = serializeTextFields(reg.getComponent<UITextRenderer>(e));
			}
			if (reg.hasComponent<Light2DComponent>(e))
			{
				const auto& l = reg.getComponent<Light2DComponent>(e);
				comps["light2D"] = {
					{"type", static_cast<uint32_t>(l.type)},
					{"color", {l.color.r, l.color.g, l.color.b, l.color.a}},
					{"direction", {l.direction.x, l.direction.y}},
					{"radius", l.radius},
					{"coneAngle", l.coneAngle},
					{"conePenumbra", l.conePenumbra},
					{"castShadows", l.castShadows},
				};
			}
			if (reg.hasComponent<ShapeButton>(e))
			{
				const auto& b = reg.getComponent<ShapeButton>(e);
				comps["shapeButton"] = {
					{"mask", b.parameterModifierMask.to_ulong()},
					{"modifierAmount", b.modifierAmount},
					{"clickPadding", b.clickPadding},
					{"requireClickStart", b.requireClickStart},
				};
			}
			if (reg.hasComponent<ShapeToggle>(e))
			{
				const auto& tg = reg.getComponent<ShapeToggle>(e);
				comps["shapeToggle"] = {
					{"mask", tg.parameterModifierMask.to_ulong()},
					{"modifierAmount", tg.modifierAmount},
					{"active", tg.active},
					{"clickPadding", tg.clickPadding},
				};
			}
			if (reg.hasComponent<ECS::FlyMovement>(e))
			{
				const auto& fm = reg.getComponent<ECS::FlyMovement>(e);
				comps["flyMovement"] = {{"speed", fm.speed}, {"sensitivity", fm.sensitivity}};
			}
			if (reg.hasComponent<ECS::FlyMovement2D>(e))
			{
				const auto& fm2 = reg.getComponent<ECS::FlyMovement2D>(e);
				comps["flyMovement2D"] = {
					{"targetPosition", {fm2.targetPosition.x, fm2.targetPosition.y, fm2.targetPosition.z}},
					{"scrollSpeed", fm2.scrollSpeed},
					{"speed", fm2.speed},
					{"isSmooth", fm2.isSmooth},
				};
			}

			return comps;
		}

		template <typename TextClass> void deserializeTextFields(TextClass& t, const nlohmann::json& tj)
		{
			std::string str = tj.value("text", "");
			t.text = FixedString<32>(str.c_str());
			t.bufferedDotCount = 0;
			t.material = tj.value("material", static_cast<uint16_t>(0));
			t.width = tj.value("width", 0.0f);
			t.height = tj.value("height", 0.0f);
			t.verticalAlignment = static_cast<TextRenderer::VerticalAlignment>(
				tj.value("verticalAlignment", static_cast<int>(TextRenderer::VerticalAlignment::Bottom)));
			t.horizontalAlignment = static_cast<TextRenderer::HorizontalAlignment>(
				tj.value("horizontalAlignment", static_cast<int>(TextRenderer::HorizontalAlignment::Left)));
		}

		void applySerializedComponents(Registry& reg, ShapeService& shapeSvc, Simulation2D& sim, Entity e,
									   const nlohmann::json& comps, vec2 deltaOffset, bool overwriteExisting)
		{
			if (comps.contains("transform"))
			{
				const auto& tj = comps["transform"];
				auto& t =
					reg.hasComponent<Transform>(e) ? reg.getComponent<Transform>(e) : reg.addComponent<Transform>(e);
				if (tj.contains("position") && tj["position"].is_array() && tj["position"].size() >= 3)
				{
					t.position = vec3(tj["position"][0].get<float>() + deltaOffset.x,
									  tj["position"][1].get<float>() + deltaOffset.y, tj["position"][2].get<float>());
				}
				if (tj.contains("rotation") && tj["rotation"].is_array() && tj["rotation"].size() >= 3)
				{
					t.rotation = vec3(tj["rotation"][0].get<float>(), tj["rotation"][1].get<float>(),
									  tj["rotation"][2].get<float>());
				}
				if (tj.contains("scale") && tj["scale"].is_array() && tj["scale"].size() >= 3)
				{
					t.scale =
						vec3(tj["scale"][0].get<float>(), tj["scale"][1].get<float>(), tj["scale"][2].get<float>());
				}
				reg.setComponentDirty(t);
			}

			if (comps.contains("shape"))
			{
				const auto& sj = comps["shape"];
				const bool existed = reg.hasComponent<Shape>(e);
				const uint16_t layer = sj.value("layer", static_cast<uint16_t>(0));
				const int32_t nextOrder = ShapeService::computeNextOrder<Shape>(reg, layer);
				auto& s = existed ? reg.getComponent<Shape>(e) : reg.addComponent<Shape>(e);
				ShapeId dfId = 0;
				std::string assetPath = sj.value("assetPath", "");
				if (!assetPath.empty())
				{
					ShapeId loadedId = shapeSvc.loadCustomShape(assetPath);
					if (loadedId != 0)
					{
						dfId = loadedId;
					}
				}
				else if (sj.contains("type") && sj["type"].is_string())
				{
					BuiltinShapes::fromName(sj["type"].get<std::string>(), dfId);
				}
				s.distanceFieldId = dfId;
				s.combination = static_cast<CombinationType>(
					sj.value("combination", static_cast<uint16_t>(CombinationType::Addition)));
				s.layer = layer;
				s.order = overwriteExisting ? sj.value("order", nextOrder) : nextOrder;
				s.material = sj.value("material", static_cast<uint16_t>(1));
				s.smoothFactor = sj.value("smoothFactor", 1.0f);
				s.hasCollisions = sj.value("hasCollisions", true);
				if (sj.contains("parameters") && sj["parameters"].is_array())
				{
					for (size_t i = 0; i < (std::min<size_t>)(8, sj["parameters"].size()); ++i)
					{
						s.parameters[i] = sj["parameters"][i].get<float>();
					}
				}
				if (deltaOffset.x != 0.0f || deltaOffset.y != 0.0f)
				{
					Shared::offsetShapeParameters(s, shapeSvc, deltaOffset);
				}
				reg.setComponentDirty(s);
			}

			if (comps.contains("uiShape"))
			{
				const auto& sj = comps["uiShape"];
				const bool existed = reg.hasComponent<UIShape>(e);
				const uint16_t layer = sj.value("layer", static_cast<uint16_t>(0));
				const int32_t nextOrder = ShapeService::computeNextOrder<UIShape>(reg, layer);
				auto& s = existed ? reg.getComponent<UIShape>(e) : reg.addComponent<UIShape>(e);
				ShapeId dfId = 0;
				std::string assetPath = sj.value("assetPath", "");
				if (!assetPath.empty())
				{
					ShapeId loadedId = shapeSvc.loadCustomShape(assetPath);
					if (loadedId != 0)
					{
						dfId = loadedId;
					}
				}
				else if (sj.contains("type") && sj["type"].is_string())
				{
					BuiltinShapes::fromName(sj["type"].get<std::string>(), dfId);
				}
				s.distanceFieldId = dfId;
				s.combination = static_cast<CombinationType>(
					sj.value("combination", static_cast<uint16_t>(CombinationType::Addition)));
				s.layer = layer;
				s.order = overwriteExisting ? sj.value("order", nextOrder) : nextOrder;
				s.material = sj.value("material", static_cast<uint16_t>(0));
				s.smoothFactor = sj.value("smoothFactor", 10.0f);
				if (sj.contains("parameters") && sj["parameters"].is_array())
				{
					for (size_t i = 0; i < (std::min<size_t>)(8, sj["parameters"].size()); ++i)
					{
						s.parameters[i] = sj["parameters"][i].get<float>();
					}
				}
				reg.setComponentDirty(s);
			}

			if (comps.contains("dot"))
			{
				const auto& dj = comps["dot"];
				auto& d = reg.hasComponent<Dot>(e) ? reg.getComponent<Dot>(e) : reg.addComponent<Dot>(e);
				d.isStatic = dj.value("isStatic", false);
				d.materialId = dj.value("materialId", 0u);
				reg.setComponentDirty(d);
			}

			if (comps.contains("rigidBody2D"))
			{
				const auto& rbj = comps["rigidBody2D"];
				bool hadRb = reg.hasComponent<RigidBody2D>(e);
				auto& rb = hadRb ? reg.getComponent<RigidBody2D>(e) : reg.addComponent<RigidBody2D>(e);
				rb.mass = rbj.value("mass", 1.0f);
				rb.type = static_cast<BodyType>(rbj.value("type", static_cast<uint8_t>(BodyType::Dynamic)));
				rb.isFixed = (rb.type == BodyType::Fixed || rbj.value("isFixed", false));
				rb.enableCollision = rbj.value("enableCollision", true);
				rb.enableShapeCollision = rbj.value("enableShapeCollision", true);
				rb.velocity = vec2(0.0f);
				rb.pendingImpulseForce = vec2(0.0f);
				rb.pendingContinuousForce = vec2(0.0f);
				reg.setComponentDirty(rb);
				if ((overwriteExisting || hadRb) && rb.simulationId != INVALID_SIMULATION_ID &&
					reg.hasComponent<Transform>(e))
				{
					vec2 pos(reg.getComponent<Transform>(e).position);
					sim.setPosition(rb.simulationId, pos);
					sim.setVelocity(rb.simulationId, vec2(0.0f));
				}
			}

			if (comps.contains("textRenderer"))
			{
				auto& tr = reg.hasComponent<TextRenderer>(e) ? reg.getComponent<TextRenderer>(e)
															 : reg.addComponent<TextRenderer>(e);
				deserializeTextFields(tr, comps["textRenderer"]);
				reg.setComponentDirty(tr);
			}

			if (comps.contains("uiTextRenderer"))
			{
				auto& utr = reg.hasComponent<UITextRenderer>(e) ? reg.getComponent<UITextRenderer>(e)
																: reg.addComponent<UITextRenderer>(e);
				deserializeTextFields(utr, comps["uiTextRenderer"]);
				reg.setComponentDirty(utr);
			}

			if (comps.contains("light2D"))
			{
				const auto& lj = comps["light2D"];
				auto& l = reg.hasComponent<Light2DComponent>(e) ? reg.getComponent<Light2DComponent>(e)
																: reg.addComponent<Light2DComponent>(e);
				l.type = static_cast<Light2DType>(lj.value("type", static_cast<uint32_t>(Light2DType::Directional)));
				if (lj.contains("color") && lj["color"].is_array() && lj["color"].size() >= 4)
				{
					l.color = vec4(lj["color"][0].get<float>(), lj["color"][1].get<float>(),
								   lj["color"][2].get<float>(), lj["color"][3].get<float>());
				}
				if (lj.contains("direction") && lj["direction"].is_array() && lj["direction"].size() >= 2)
				{
					l.direction = vec2(lj["direction"][0].get<float>(), lj["direction"][1].get<float>());
				}
				l.radius = lj.value("radius", 10.0f);
				l.coneAngle = lj.value("coneAngle", 45.0f);
				l.conePenumbra = lj.value("conePenumbra", 10.0f);
				l.castShadows = lj.value("castShadows", true);
				reg.setComponentDirty(l);
			}

			if (comps.contains("shapeButton"))
			{
				const auto& bj = comps["shapeButton"];
				auto& b = reg.hasComponent<ShapeButton>(e) ? reg.getComponent<ShapeButton>(e)
														   : reg.addComponent<ShapeButton>(e);
				b.state = ButtonState::Off;
				b.hovered = false;
				b.parameterModifierMask = std::bitset<8>(bj.value("mask", 0UL));
				b.modifierAmount = bj.value("modifierAmount", 0.0f);
				b.clickPadding = bj.value("clickPadding", 10.0f);
				b.requireClickStart = bj.value("requireClickStart", true);
				reg.setComponentDirty(b);
			}

			if (comps.contains("shapeToggle"))
			{
				const auto& tgj = comps["shapeToggle"];
				auto& tg = reg.hasComponent<ShapeToggle>(e) ? reg.getComponent<ShapeToggle>(e)
															: reg.addComponent<ShapeToggle>(e);
				tg.state = ButtonState::Off;
				tg.hovered = false;
				tg.parameterModifierMask = std::bitset<8>(tgj.value("mask", 0UL));
				tg.modifierAmount = tgj.value("modifierAmount", 0.0f);
				tg.active = tgj.value("active", false);
				tg.clickPadding = tgj.value("clickPadding", 10.0f);
				reg.setComponentDirty(tg);
			}

			if (comps.contains("flyMovement"))
			{
				const auto& fmj = comps["flyMovement"];
				auto& fm = reg.hasComponent<ECS::FlyMovement>(e) ? reg.getComponent<ECS::FlyMovement>(e)
																 : reg.addComponent<ECS::FlyMovement>(e);
				fm.speed = fmj.value("speed", 1.0f);
				fm.sensitivity = fmj.value("sensitivity", 0.12f);
				reg.setComponentDirty(fm);
			}

			if (comps.contains("flyMovement2D"))
			{
				const auto& fm2j = comps["flyMovement2D"];
				auto& fm2 = reg.hasComponent<ECS::FlyMovement2D>(e) ? reg.getComponent<ECS::FlyMovement2D>(e)
																	: reg.addComponent<ECS::FlyMovement2D>(e);
				if (fm2j.contains("targetPosition") && fm2j["targetPosition"].is_array() &&
					fm2j["targetPosition"].size() >= 3)
				{
					fm2.targetPosition = vec3(fm2j["targetPosition"][0].get<float>() + deltaOffset.x,
											  fm2j["targetPosition"][1].get<float>() + deltaOffset.y,
											  fm2j["targetPosition"][2].get<float>());
				}
				fm2.scrollSpeed = fm2j.value("scrollSpeed", 5.0f);
				fm2.speed = fm2j.value("speed", 1.0f);
				fm2.isSmooth = fm2j.value("isSmooth", true);
				reg.setComponentDirty(fm2);
			}
		}

	} // namespace

	vec2 SceneOperations::getSelectedPosition() const
	{
		if (m_ctx.selectedGroupId != 0)
		{
			auto* g = m_ctx.findGroup(m_ctx.selectedGroupId);
			if (g && (!g->entities.empty() || !g->clusterIds.empty()))
			{
				if (!g->entities.empty())
					return getEntityPosition(g->entities[0]);
				if (!g->clusterIds.empty())
				{
					auto* c = m_ctx.services->clusters().getById(g->clusterIds[0]);
					if (c)
						return c->position;
				}
			}
		}
		if (m_ctx.selectedClusterId != 0)
		{
			auto* c = m_ctx.services->clusters().getById(m_ctx.selectedClusterId);
			if (c)
			{
				return c->position;
			}
		}
		if (m_ctx.selectedEntity != INVALID_ENTITY)
		{
			return getEntityPosition(m_ctx.selectedEntity);
		}
		return vec2(0.0f);
	}

	void SceneOperations::setSelectedPosition(vec2 newPos)
	{
		if (m_ctx.selectedClusterId != 0)
		{
			setClusterPosition(m_ctx.selectedClusterId, newPos);
		}
		else if (m_ctx.selectedEntity != INVALID_ENTITY)
		{
			setEntityPosition(m_ctx.selectedEntity, newPos);
		}
	}

	void SceneOperations::deleteSelected()
	{
		// Collect entities to delete
		std::unordered_set<Entity> entitiesToDelete = m_ctx.selectedEntities;
		if (m_ctx.selectedEntity != INVALID_ENTITY)
			entitiesToDelete.insert(m_ctx.selectedEntity);

		// Collect clusters to delete
		std::unordered_set<uint32_t> clustersToDelete = m_ctx.selectedClusterIds;
		if (m_ctx.selectedClusterId != 0)
			clustersToDelete.insert(m_ctx.selectedClusterId);

		if (m_ctx.selectedGroupId != 0 && entitiesToDelete.empty() && clustersToDelete.empty())
		{
			ungroupSelected();
			return;
		}
		if (entitiesToDelete.empty() && clustersToDelete.empty())
		{
			return;
		}

		for (uint32_t cId : clustersToDelete)
		{
			removeClusterFromAllGroups(cId);
			m_ctx.clusterRestData.erase(cId);
			if (const auto* cluster = m_ctx.services->clusters().getById(cId))
			{
				for (Entity member : cluster->entities)
				{
					ShapeBindingSystem::clearReferencesToEntity(*m_ctx.registry, member);
				}
			}
			m_ctx.services->clusters().destroyCluster(cId);
		}

		// If any Spring or DistanceConstraint connects to an entity being deleted, destroy that constraint entity too
		auto springArray = m_ctx.registry->getComponentArray<Spring>();
		if (springArray)
		{
			for (size_t i = 0; i < springArray->getSize(); ++i)
			{
				auto& sp = springArray->getDataAtIdx(i);
				if (entitiesToDelete.count(sp.entityA) || entitiesToDelete.count(sp.entityB))
				{
					Entity spEnt = springArray->getEntityAtIdx(i);
					if (!entitiesToDelete.count(spEnt) && !m_ctx.registry->isEntityDestroyed(spEnt))
					{
						m_ctx.services->names().removeName(spEnt);
						m_ctx.services->tags().removeAllTags(spEnt);
						m_ctx.registry->destroyEntity(spEnt);
					}
				}
			}
		}

		auto dcArray = m_ctx.registry->getComponentArray<DistanceConstraint>();
		if (dcArray)
		{
			for (size_t i = 0; i < dcArray->getSize(); ++i)
			{
				auto& dc = dcArray->getDataAtIdx(i);
				if (entitiesToDelete.count(dc.entityA) || entitiesToDelete.count(dc.entityB))
				{
					Entity dcEnt = dcArray->getEntityAtIdx(i);
					if (!entitiesToDelete.count(dcEnt) && !m_ctx.registry->isEntityDestroyed(dcEnt))
					{
						m_ctx.services->names().removeName(dcEnt);
						m_ctx.services->tags().removeAllTags(dcEnt);
						m_ctx.registry->destroyEntity(dcEnt);
					}
				}
			}
		}

		Entity camEntity = m_ctx.services->render().getCameraEntity();
		for (Entity e : entitiesToDelete)
		{
			if (e == camEntity || m_ctx.registry->isEntityDestroyed(e))
				continue; // Do not delete main camera or already destroyed cluster members

			removeFromAllGroups(e);

			auto* cluster = m_ctx.services->clusters().getClusterForEntity(e);
			if (cluster)
			{
				auto it = std::find(cluster->entities.begin(), cluster->entities.end(), e);
				if (it != cluster->entities.end())
				{
					cluster->entities.erase(it);
				}

				for (auto nit = cluster->localNames.begin(); nit != cluster->localNames.end();)
				{
					if (nit->second == e)
					{
						nit = cluster->localNames.erase(nit);
					}
					else
					{
						++nit;
					}
				}
			}
			ShapeBindingSystem::clearReferencesToEntity(*m_ctx.registry, e);
			m_ctx.services->names().removeName(e);
			m_ctx.services->tags().removeAllTags(e);
			m_ctx.registry->destroyEntity(e);
		}

		m_ctx.registry->freeRemovedComponents();
		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.uiRenderContext->shapesNeedUpdate = true;
		deselectAll();
		refreshMissingAssets(false);
		m_ctx.isSceneDirty = true;
		m_pendingUndoSync = true;
	}

	std::string SceneOperations::makeUniqueEntityName(const std::string& baseName) const
	{
		if (baseName.empty())
		{
			return "";
		}
		if (m_ctx.services->names().getEntityByName(baseName) == MAX_ENTITIES)
		{
			return baseName;
		}

		std::string stem = baseName;
		const size_t copyPos = stem.rfind("_copy");
		if (copyPos != std::string::npos)
		{
			const std::string suffix = stem.substr(copyPos + 5);
			bool isCopySuffix = suffix.empty();
			if (!isCopySuffix && suffix.size() >= 2 && suffix[0] == '_')
			{
				isCopySuffix =
					std::all_of(suffix.begin() + 1, suffix.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
			}
			if (isCopySuffix)
			{
				stem = stem.substr(0, copyPos);
			}
		}

		std::string candidate = stem + "_copy";
		if (m_ctx.services->names().getEntityByName(candidate) == MAX_ENTITIES)
		{
			return candidate;
		}
		for (int idx = 2;; ++idx)
		{
			candidate = stem + "_copy_" + std::to_string(idx);
			if (m_ctx.services->names().getEntityByName(candidate) == MAX_ENTITIES)
			{
				return candidate;
			}
		}
	}

	std::string SceneOperations::makeUniqueClusterName(const std::string& baseName) const
	{
		if (baseName.empty())
		{
			return "";
		}
		if (m_ctx.services->clusters().getByName(baseName) == nullptr)
		{
			return baseName;
		}

		std::string stem = baseName;
		const size_t copyPos = stem.rfind("_copy");
		if (copyPos != std::string::npos)
		{
			const std::string suffix = stem.substr(copyPos + 5);
			bool isCopySuffix = suffix.empty();
			if (!isCopySuffix && suffix.size() >= 2 && suffix[0] == '_')
			{
				isCopySuffix =
					std::all_of(suffix.begin() + 1, suffix.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
			}
			if (isCopySuffix)
			{
				stem = stem.substr(0, copyPos);
			}
		}

		std::string candidate = stem + "_copy";
		if (m_ctx.services->clusters().getByName(candidate) == nullptr)
		{
			return candidate;
		}
		for (int idx = 2;; ++idx)
		{
			candidate = stem + "_copy_" + std::to_string(idx);
			if (m_ctx.services->clusters().getByName(candidate) == nullptr)
			{
				return candidate;
			}
		}
	}

	bool SceneOperations::captureSelectionPayload(nlohmann::json& outJson, vec2& outAnchor) const
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return false;
		}

		const Entity camEntity = m_ctx.services->render().getCameraEntity();

		std::unordered_set<uint32_t> clusterSet = m_ctx.selectedClusterIds;
		if (m_ctx.selectedClusterId != 0)
		{
			clusterSet.insert(m_ctx.selectedClusterId);
		}

		std::unordered_set<Entity> entitySet = m_ctx.selectedEntities;
		if (m_ctx.selectedEntity != INVALID_ENTITY)
		{
			entitySet.insert(m_ctx.selectedEntity);
		}

		if (m_ctx.selectedGroupId != 0)
		{
			if (const auto* g = m_ctx.findGroup(m_ctx.selectedGroupId))
			{
				for (Entity ge : g->entities)
				{
					entitySet.insert(ge);
				}
				for (uint32_t gc : g->clusterIds)
				{
					clusterSet.insert(gc);
				}
			}
		}

		std::vector<uint32_t> clusterIds;
		clusterIds.reserve(clusterSet.size());
		std::unordered_set<Entity> capturedClusterMembers;
		for (uint32_t cId : clusterSet)
		{
			const auto* cluster = m_ctx.services->clusters().getById(cId);
			if (!cluster)
			{
				continue;
			}
			clusterIds.push_back(cId);
			for (Entity member : cluster->entities)
			{
				capturedClusterMembers.insert(member);
			}
		}
		std::sort(clusterIds.begin(), clusterIds.end());

		std::vector<Entity> standaloneEntities;
		standaloneEntities.reserve(entitySet.size());
		for (Entity e : entitySet)
		{
			if (e == INVALID_ENTITY || e == camEntity || m_ctx.registry->isEntityDestroyed(e) ||
				capturedClusterMembers.count(e))
			{
				continue;
			}
			const bool isPureConstraint =
				(m_ctx.registry->hasComponent<Spring>(e) || m_ctx.registry->hasComponent<DistanceConstraint>(e)) &&
				!m_ctx.registry->hasComponent<Transform>(e) && !m_ctx.registry->hasComponent<Shape>(e) &&
				!m_ctx.registry->hasComponent<UIShape>(e) && !m_ctx.registry->hasComponent<Dot>(e) &&
				!m_ctx.registry->hasComponent<TextRenderer>(e) && !m_ctx.registry->hasComponent<UITextRenderer>(e) &&
				!m_ctx.registry->hasComponent<Light2DComponent>(e);
			if (isPureConstraint)
			{
				continue;
			}
			standaloneEntities.push_back(e);
		}
		std::sort(standaloneEntities.begin(), standaloneEntities.end(),
				  [&](Entity a, Entity b)
				  {
					  const bool aShape = m_ctx.registry->hasComponent<Shape>(a);
					  const bool bShape = m_ctx.registry->hasComponent<Shape>(b);
					  if (aShape && bShape)
					  {
						  const auto& sa = m_ctx.registry->getComponent<Shape>(a);
						  const auto& sb = m_ctx.registry->getComponent<Shape>(b);
						  if (sa.layer != sb.layer)
							  return sa.layer < sb.layer;
						  if (sa.order != sb.order)
							  return sa.order < sb.order;
					  }
					  return a < b;
				  });

		if (standaloneEntities.empty() && clusterIds.empty())
		{
			return false;
		}

		outJson = nlohmann::json::object();
		outJson["version"] = 1;

		std::unordered_map<Entity, size_t> entityToPayloadIdx;
		nlohmann::json entitiesJson = nlohmann::json::array();

		vec2 boundsMin(std::numeric_limits<float>::max());
		vec2 boundsMax(-std::numeric_limits<float>::max());
		bool hasBounds = false;
		vec2 posAccum(0.0f);
		size_t posCount = 0;

		auto accumulateEntityAnchor = [&](Entity ent)
		{
			vec2 mn(0.0f);
			vec2 mx(0.0f);
			if (getEntityWorldBounds(ent, mn, mx))
			{
				boundsMin = glm::min(boundsMin, mn);
				boundsMax = glm::max(boundsMax, mx);
				hasBounds = true;
			}
			posAccum += getEntityPosition(ent);
			++posCount;
		};

		for (Entity e : standaloneEntities)
		{
			entityToPayloadIdx[e] = entitiesJson.size();
			nlohmann::json ej = nlohmann::json::object();
			std::string gName = m_ctx.services->names().getName(e);
			if (!gName.empty())
			{
				ej["name"] = gName;
			}
			const auto& tags = m_ctx.services->tags().getTags(e);
			if (!tags.empty())
			{
				ej["tags"] = tags;
			}
			ej["components"] = serializeEntityComponents(*m_ctx.registry, m_ctx.services->shapes(), e);
			entitiesJson.push_back(std::move(ej));
			accumulateEntityAnchor(e);
		}
		outJson["entities"] = std::move(entitiesJson);

		// Build cluster payload member table first so cross-cluster & standalone->cluster bindings/constraints remap
		// cleanly
		std::unordered_map<Entity, ClipboardClusterMemberRef> clusterMemberToPayloadRef;
		std::vector<std::unordered_map<Entity, size_t>> perClusterMemberToIdx;
		nlohmann::json clustersJson = nlohmann::json::array();
		for (uint32_t cId : clusterIds)
		{
			const auto* cluster = m_ctx.services->clusters().getById(cId);
			if (!cluster)
			{
				continue;
			}
			const size_t cIdx = clustersJson.size();
			nlohmann::json cj = nlohmann::json::object();
			cj["name"] = cluster->name;
			cj["type"] = cluster->type;
			cj["assetPath"] = cluster->assetPath;
			cj["position"] = {cluster->position.x, cluster->position.y};
			cj["rotation"] = cluster->rotation;
			cj["tags"] = cluster->tags;
			cj["hasOverrideMetadata"] = cluster->hasOverrideMetadata;

			std::unordered_map<Entity, size_t> memberToIdx;
			nlohmann::json membersJson = nlohmann::json::array();
			for (size_t mi = 0; mi < cluster->entities.size(); ++mi)
			{
				Entity me = cluster->entities[mi];
				if (me == INVALID_ENTITY || m_ctx.registry->isEntityDestroyed(me))
				{
					continue;
				}
				const size_t mIdx = membersJson.size();
				memberToIdx[me] = mIdx;
				clusterMemberToPayloadRef[me] = {cIdx, mIdx};

				nlohmann::json mj = nlohmann::json::object();
				Entity srcId = cluster->getSourceEntityId(me);
				if (srcId != INVALID_ENTITY)
				{
					mj["sourceEntityId"] = srcId;
				}
				for (const auto& [ln, le] : cluster->localNames)
				{
					if (le == me)
					{
						mj["localName"] = ln;
						break;
					}
				}
				std::string gName = m_ctx.services->names().getName(me);
				if (!gName.empty())
				{
					mj["globalName"] = gName;
				}
				mj["overrides"] = cluster->getOverrides(me);
				const auto& mTags = m_ctx.services->tags().getTags(me);
				if (!mTags.empty())
				{
					mj["tags"] = mTags;
				}
				mj["components"] = serializeEntityComponents(*m_ctx.registry, m_ctx.services->shapes(), me);
				membersJson.push_back(std::move(mj));
				accumulateEntityAnchor(me);
			}
			cj["members"] = std::move(membersJson);

			if (cluster->entities.empty())
			{
				posAccum += cluster->position;
				++posCount;
			}

			// Fallback internal constraints in case asset file is unavailable when pasting
			cj["constraints"] = serializeConstraintsBetweenEntities(*m_ctx.registry, memberToIdx);

			perClusterMemberToIdx.push_back(std::move(memberToIdx));
			clustersJson.push_back(std::move(cj));
		}

		// Serialize cluster-level shapeBindings now that all cluster member refs are known
		for (size_t cIdx = 0; cIdx < clustersJson.size(); ++cIdx)
		{
			nlohmann::json clusterBindingsJson = nlohmann::json::array();
			for (const auto& [me, ownerIdx] : perClusterMemberToIdx[cIdx])
			{
				nlohmann::json entry =
					serializeShapeParamBindingsEntry(*m_ctx.registry, me, ownerIdx, perClusterMemberToIdx[cIdx],
													 &clusterMemberToPayloadRef, &entityToPayloadIdx);
				if (!entry.is_null())
				{
					clusterBindingsJson.push_back(std::move(entry));
				}
			}
			clustersJson[cIdx]["shapeBindings"] = std::move(clusterBindingsJson);
		}
		outJson["clusters"] = std::move(clustersJson);

		auto writeConstraintEndpoint = [&](nlohmann::json& cj, Entity ent, const char* idxKey,
										   const char* clusterIdxKey, const char* clusterMemberIdxKey,
										   int& outClusterOwner) -> bool
		{
			if (auto itS = entityToPayloadIdx.find(ent); itS != entityToPayloadIdx.end())
			{
				cj[idxKey] = itS->second;
				outClusterOwner = -1;
				return true;
			}
			if (auto itC = clusterMemberToPayloadRef.find(ent); itC != clusterMemberToPayloadRef.end())
			{
				cj[clusterIdxKey] = itC->second.clusterIdx;
				cj[clusterMemberIdxKey] = itC->second.memberIdx;
				outClusterOwner = static_cast<int>(itC->second.clusterIdx);
				return true;
			}
			return false;
		};

		nlohmann::json constraintsJson = nlohmann::json::array();
		if (auto springArray = m_ctx.registry->getComponentArray<Spring>())
		{
			for (size_t i = 0; i < springArray->getSize(); ++i)
			{
				Entity ce = springArray->getEntityAtIdx(i);
				const auto& sp = springArray->getDataAtIdx(i);
				nlohmann::json cj;
				int ownerA = -2;
				int ownerB = -2;
				if (writeConstraintEndpoint(cj, sp.entityA, "indexA", "clusterIndexA", "clusterMemberIndexA", ownerA) &&
					writeConstraintEndpoint(cj, sp.entityB, "indexB", "clusterIndexB", "clusterMemberIndexB", ownerB))
				{
					if (ownerA >= 0 && ownerA == ownerB)
					{
						continue; // Internal to a single cluster (handled by cluster asset/fallback)
					}
					cj["kind"] = "spring";
					cj["stiffness"] = sp.stiffness;
					cj["restDistance"] = sp.restDistance;
					std::string cName = m_ctx.services->names().getName(ce);
					if (!cName.empty())
					{
						cj["name"] = cName;
					}
					constraintsJson.push_back(std::move(cj));
				}
			}
		}
		if (auto dcArray = m_ctx.registry->getComponentArray<DistanceConstraint>())
		{
			for (size_t i = 0; i < dcArray->getSize(); ++i)
			{
				Entity ce = dcArray->getEntityAtIdx(i);
				const auto& dc = dcArray->getDataAtIdx(i);
				nlohmann::json cj;
				int ownerA = -2;
				int ownerB = -2;
				if (writeConstraintEndpoint(cj, dc.entityA, "indexA", "clusterIndexA", "clusterMemberIndexA", ownerA) &&
					writeConstraintEndpoint(cj, dc.entityB, "indexB", "clusterIndexB", "clusterMemberIndexB", ownerB))
				{
					if (ownerA >= 0 && ownerA == ownerB)
					{
						continue; // Internal to a single cluster (handled by cluster asset/fallback)
					}
					cj["kind"] = "distanceConstraint";
					cj["distance"] = dc.distance;
					std::string cName = m_ctx.services->names().getName(ce);
					if (!cName.empty())
					{
						cj["name"] = cName;
					}
					constraintsJson.push_back(std::move(cj));
				}
			}
		}
		outJson["constraints"] = std::move(constraintsJson);

		nlohmann::json shapeBindingsJson = nlohmann::json::array();
		for (size_t ownerIdx = 0; ownerIdx < standaloneEntities.size(); ++ownerIdx)
		{
			nlohmann::json entry =
				serializeShapeParamBindingsEntry(*m_ctx.registry, standaloneEntities[ownerIdx], ownerIdx,
												 entityToPayloadIdx, &clusterMemberToPayloadRef);
			if (!entry.is_null())
			{
				shapeBindingsJson.push_back(std::move(entry));
			}
		}
		outJson["shapeBindings"] = std::move(shapeBindingsJson);

		if (hasBounds)
		{
			outAnchor = (boundsMin + boundsMax) * 0.5f;
		}
		else if (posCount > 0)
		{
			outAnchor = posAccum / static_cast<float>(posCount);
		}
		else
		{
			outAnchor = vec2(0.0f);
		}
		outJson["anchor"] = {outAnchor.x, outAnchor.y};
		return true;
	}

	void SceneOperations::instantiateSelectionPayload(const nlohmann::json& j, vec2 deltaOffset)
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr || m_ctx.simulation2D == nullptr)
		{
			return;
		}

		std::vector<Entity> spawnedEntities;
		std::vector<uint32_t> spawnedClusterIds;

		if (j.contains("entities") && j["entities"].is_array())
		{
			for (const auto& ej : j["entities"])
			{
				Entity newEnt = m_ctx.registry->createEntity();
				if (ej.contains("components") && ej["components"].is_object())
				{
					applySerializedComponents(*m_ctx.registry, m_ctx.services->shapes(), *m_ctx.simulation2D, newEnt,
											  ej["components"], deltaOffset, false);
				}

				if (ej.contains("name") && ej["name"].is_string())
				{
					std::string uniqueName = makeUniqueEntityName(ej["name"].get<std::string>());
					if (!uniqueName.empty())
					{
						m_ctx.services->names().setName(newEnt, uniqueName);
					}
				}

				if (ej.contains("tags") && ej["tags"].is_array())
				{
					for (const auto& t : ej["tags"])
					{
						if (t.is_string())
						{
							m_ctx.services->tags().addTag(newEnt, t.get<std::string>());
						}
					}
				}

				spawnedEntities.push_back(newEnt);
			}
		}

		std::vector<std::vector<Entity>> spawnedClusterMembers;
		if (j.contains("clusters") && j["clusters"].is_array())
		{
			spawnedClusterMembers.reserve(j["clusters"].size());
			for (const auto& cj : j["clusters"])
			{
				std::string assetPath = cj.value("assetPath", "");
				std::string origName = cj.value("name", "");
				std::string uniqueName = makeUniqueClusterName(origName);
				vec2 basePos(0.0f);
				if (cj.contains("position") && cj["position"].is_array() && cj["position"].size() >= 2)
				{
					basePos.x = cj["position"][0].get<float>();
					basePos.y = cj["position"][1].get<float>();
				}
				vec2 targetPos = basePos + deltaOffset;
				float rotation = cj.value("rotation", 0.0f);
				std::vector<std::string> clusterTags;
				if (cj.contains("tags") && cj["tags"].is_array())
				{
					for (const auto& t : cj["tags"])
					{
						if (t.is_string())
						{
							clusterTags.push_back(t.get<std::string>());
						}
					}
				}

				std::filesystem::path resolved = resolveClusterPath(assetPath);
				std::error_code ec;
				ClusterInstance* newCluster = nullptr;

				if (!assetPath.empty() && std::filesystem::exists(resolved, ec))
				{
					newCluster = &m_ctx.services->clusters().instantiate(assetPath, targetPos, rotation, uniqueName,
																		 clusterTags);
					m_ctx.clusterAssetWriteTimes[ShapeService::normalizePath(resolved.string())] =
						std::filesystem::last_write_time(resolved, ec);
				}
				else
				{
					ClusterInstance fallback;
					fallback.name = uniqueName;
					fallback.type = cj.value("type", "");
					fallback.assetPath = assetPath;
					fallback.position = targetPos;
					fallback.rotation = rotation;
					fallback.tags = clusterTags;
					fallback.hasOverrideMetadata = cj.value("hasOverrideMetadata", false);
					newCluster = &m_ctx.services->clusters().addInstance(std::move(fallback));
				}

				std::vector<Entity> matchedByOrder;
				if (newCluster && cj.contains("members") && cj["members"].is_array())
				{
					matchedByOrder.assign(cj["members"].size(), INVALID_ENTITY);
					std::unordered_set<Entity> alreadyMatched;
					const bool manualCluster = newCluster->entities.empty();

					for (size_t mi = 0; mi < cj["members"].size(); ++mi)
					{
						const auto& mj = cj["members"][mi];
						Entity targetMember = INVALID_ENTITY;

						if (manualCluster)
						{
							targetMember = m_ctx.registry->createEntity();
							newCluster->entities.push_back(targetMember);
							if (mj.contains("sourceEntityId"))
							{
								newCluster->sourceEntityIds[targetMember] = mj["sourceEntityId"].get<Entity>();
							}
							if (mj.contains("localName") && mj["localName"].is_string())
							{
								newCluster->localNames[mj["localName"].get<std::string>()] = targetMember;
							}
						}
						else
						{
							if (mj.contains("sourceEntityId"))
							{
								Entity srcId = mj["sourceEntityId"].get<Entity>();
								for (const auto& [me, se] : newCluster->sourceEntityIds)
								{
									if (se == srcId && !alreadyMatched.count(me))
									{
										targetMember = me;
										break;
									}
								}
							}
							if (targetMember == INVALID_ENTITY && mj.contains("localName") &&
								mj["localName"].is_string())
							{
								Entity byName = newCluster->getEntity(mj["localName"].get<std::string>());
								if (byName != INVALID_ENTITY && !alreadyMatched.count(byName))
								{
									targetMember = byName;
								}
							}
							if (targetMember == INVALID_ENTITY && mi < newCluster->entities.size() &&
								!alreadyMatched.count(newCluster->entities[mi]))
							{
								targetMember = newCluster->entities[mi];
							}
						}

						if (targetMember == INVALID_ENTITY)
						{
							continue;
						}
						alreadyMatched.insert(targetMember);
						matchedByOrder[mi] = targetMember;

						if (mj.contains("components") && mj["components"].is_object())
						{
							applySerializedComponents(*m_ctx.registry, m_ctx.services->shapes(), *m_ctx.simulation2D,
													  targetMember, mj["components"], deltaOffset, true);
						}

						if (mj.contains("globalName") && mj["globalName"].is_string())
						{
							std::string uniqueGlobalName = makeUniqueEntityName(mj["globalName"].get<std::string>());
							if (!uniqueGlobalName.empty())
							{
								m_ctx.services->names().setName(targetMember, uniqueGlobalName);
							}
						}

						if (mj.contains("tags") && mj["tags"].is_array())
						{
							for (const auto& t : mj["tags"])
							{
								if (t.is_string())
								{
									m_ctx.services->tags().addTag(targetMember, t.get<std::string>());
								}
							}
						}

						uint32_t overrides = mj.value("overrides", 0u);
						if (overrides != 0u)
						{
							newCluster->entityOverrides[targetMember] = overrides;
							newCluster->hasOverrideMetadata = true;
						}
					}

					if (manualCluster && cj.contains("constraints") && cj["constraints"].is_array())
					{
						for (const auto& ccj : cj["constraints"])
						{
							size_t idxA = ccj.value("indexA", static_cast<size_t>(-1));
							size_t idxB = ccj.value("indexB", static_cast<size_t>(-1));
							if (idxA >= matchedByOrder.size() || idxB >= matchedByOrder.size())
							{
								continue;
							}
							Entity entA = matchedByOrder[idxA];
							Entity entB = matchedByOrder[idxB];
							if (entA == INVALID_ENTITY || entB == INVALID_ENTITY)
							{
								continue;
							}
							std::string kind = ccj.value("kind", "");
							Entity cEnt = m_ctx.registry->createEntity();
							if (kind == "spring")
							{
								auto& sp = m_ctx.registry->addComponent<Spring>(cEnt);
								sp.entityA = entA;
								sp.entityB = entB;
								sp.stiffness = ccj.value("stiffness", 1.0f);
								sp.restDistance = ccj.value("restDistance", 1.0f);
								m_ctx.registry->setComponentDirty(sp);
							}
							else if (kind == "distanceConstraint")
							{
								auto& dc = m_ctx.registry->addComponent<DistanceConstraint>(cEnt);
								dc.entityA = entA;
								dc.entityB = entB;
								dc.distance = ccj.value("distance", 1.0f);
								m_ctx.registry->setComponentDirty(dc);
							}
						}
					}
				}

				spawnedClusterMembers.push_back(std::move(matchedByOrder));

				if (newCluster)
				{
					m_ctx.clusterRestData.erase(newCluster->id);
					spawnedClusterIds.push_back(newCluster->id);
				}
			}

			// Restore cluster-level shapeBindings after all clusters are instantiated so cross-cluster refs resolve
			for (size_t cIdx = 0; cIdx < j["clusters"].size() && cIdx < spawnedClusterMembers.size(); ++cIdx)
			{
				const auto& cj = j["clusters"][cIdx];
				if (cj.contains("shapeBindings"))
				{
					deserializeShapeParamBindingsArray(*m_ctx.registry, cj["shapeBindings"],
													   spawnedClusterMembers[cIdx], &spawnedClusterMembers,
													   &spawnedEntities);
				}
			}
		}

		// Restore standalone + cross-cluster constraints now that both standalone entities and clusters exist
		if (j.contains("constraints") && j["constraints"].is_array())
		{
			auto resolveConstraintEndpoint = [&](const nlohmann::json& cj, const char* idxKey,
												 const char* clusterIdxKey, const char* clusterMemberIdxKey) -> Entity
			{
				if (cj.contains(idxKey))
				{
					const size_t idx = cj.value(idxKey, static_cast<size_t>(-1));
					if (idx < spawnedEntities.size())
					{
						return spawnedEntities[idx];
					}
					return INVALID_ENTITY;
				}
				if (cj.contains(clusterIdxKey) && cj.contains(clusterMemberIdxKey))
				{
					const size_t cIdx = cj.value(clusterIdxKey, static_cast<size_t>(-1));
					const size_t mIdx = cj.value(clusterMemberIdxKey, static_cast<size_t>(-1));
					if (cIdx < spawnedClusterMembers.size() && mIdx < spawnedClusterMembers[cIdx].size())
					{
						return spawnedClusterMembers[cIdx][mIdx];
					}
				}
				return INVALID_ENTITY;
			};

			for (const auto& cj : j["constraints"])
			{
				const Entity entA = resolveConstraintEndpoint(cj, "indexA", "clusterIndexA", "clusterMemberIndexA");
				const Entity entB = resolveConstraintEndpoint(cj, "indexB", "clusterIndexB", "clusterMemberIndexB");
				if (entA == INVALID_ENTITY || entB == INVALID_ENTITY)
				{
					continue;
				}
				std::string kind = cj.value("kind", "");

				Entity cEnt = m_ctx.registry->createEntity();
				if (kind == "spring")
				{
					auto& sp = m_ctx.registry->addComponent<Spring>(cEnt);
					sp.entityA = entA;
					sp.entityB = entB;
					sp.stiffness = cj.value("stiffness", 1.0f);
					sp.restDistance = cj.value("restDistance", 1.0f);
					m_ctx.registry->setComponentDirty(sp);
				}
				else if (kind == "distanceConstraint")
				{
					auto& dc = m_ctx.registry->addComponent<DistanceConstraint>(cEnt);
					dc.entityA = entA;
					dc.entityB = entB;
					dc.distance = cj.value("distance", 1.0f);
					m_ctx.registry->setComponentDirty(dc);
				}

				if (cj.contains("name") && cj["name"].is_string())
				{
					std::string uniqueName = makeUniqueEntityName(cj["name"].get<std::string>());
					if (!uniqueName.empty())
					{
						m_ctx.services->names().setName(cEnt, uniqueName);
					}
				}
			}
		}

		if (j.contains("shapeBindings"))
		{
			deserializeShapeParamBindingsArray(*m_ctx.registry, j["shapeBindings"], spawnedEntities,
											   &spawnedClusterMembers, &spawnedEntities);
		}

		ShapeBindingSystem::update(*m_ctx.registry);
		syncAllConstraintsClusterMembership();
		if (!m_ctx.isSimulating)
		{
			flushDesignPhysicsSync();
		}

		m_ctx.worldRenderContext->shapesNeedUpdate = true;
		m_ctx.uiRenderContext->shapesNeedUpdate = true;

		deselectAll();
		for (Entity e : spawnedEntities)
		{
			m_ctx.selectedEntities.insert(e);
		}
		for (uint32_t cId : spawnedClusterIds)
		{
			m_ctx.selectedClusterIds.insert(cId);
		}
		m_ctx.selectedEntity = spawnedEntities.empty() ? INVALID_ENTITY : spawnedEntities.front();
		m_ctx.selectedClusterId = spawnedClusterIds.empty() ? 0 : spawnedClusterIds.front();

		if (!spawnedClusterIds.empty())
		{
			m_ctx.shiftAnchorItem = {HierarchyItemType::Cluster, spawnedClusterIds.front()};
			m_ctx.hasShiftAnchor = true;
		}
		else if (!spawnedEntities.empty())
		{
			m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(spawnedEntities.front())};
			m_ctx.hasShiftAnchor = true;
		}

		if (!spawnedEntities.empty() || !spawnedClusterIds.empty())
		{
			m_ctx.isSceneDirty = true;
			m_pendingUndoSync = true;
		}
	}

	void SceneOperations::copySelected()
	{
		nlohmann::json payload;
		vec2 anchor(0.0f);
		if (!captureSelectionPayload(payload, anchor))
		{
			return;
		}

		auto& clipboard = Tools::ToolsSession::getInstance().sceneClipboard();
		clipboard.hasData = true;
		clipboard.fromCut = false;
		clipboard.pasteCount = 0;
		clipboard.anchorWorld = anchor;
		clipboard.data = std::move(payload);
	}

	void SceneOperations::cutSelected()
	{
		nlohmann::json payload;
		vec2 anchor(0.0f);
		if (!captureSelectionPayload(payload, anchor))
		{
			return;
		}

		auto& clipboard = Tools::ToolsSession::getInstance().sceneClipboard();
		clipboard.hasData = true;
		clipboard.fromCut = true;
		clipboard.pasteCount = 0;
		clipboard.anchorWorld = anchor;
		clipboard.data = std::move(payload);

		deleteSelected();
	}

	bool SceneOperations::canPaste() const
	{
		const auto& clipboard = Tools::ToolsSession::getInstance().sceneClipboard();
		if (!clipboard.hasData || !clipboard.data.is_object())
		{
			return false;
		}
		const bool hasEnts = clipboard.data.contains("entities") && clipboard.data["entities"].is_array() &&
							 !clipboard.data["entities"].empty();
		const bool hasClusters = clipboard.data.contains("clusters") && clipboard.data["clusters"].is_array() &&
								 !clipboard.data["clusters"].empty();
		return hasEnts || hasClusters;
	}

	void SceneOperations::pasteClipboard(const vec2* targetWorldCenter)
	{
		if (!canPaste())
		{
			return;
		}

		auto& clipboard = Tools::ToolsSession::getInstance().sceneClipboard();
		vec2 deltaOffset(0.0f);

		if (targetWorldCenter != nullptr)
		{
			deltaOffset = *targetWorldCenter - clipboard.anchorWorld;
		}
		else
		{
			const auto& cam = m_ctx.registry->getComponent<Transform>(m_ctx.services->render().getCameraEntity());
			const float winW = (std::max)(1.0f, static_cast<float>(WeirdRenderer::Display::width));
			const float winH = (std::max)(1.0f, static_cast<float>(WeirdRenderer::Display::height));
			const vec2 vpTopLeft = ECS::Camera::screenPositionToWorldPosition2D(
				cam, vec2(EditorContext::LEFT_PANEL_WIDTH, EditorContext::BOTTOM_BAR_HEIGHT));
			const vec2 vpBottomRight = ECS::Camera::screenPositionToWorldPosition2D(
				cam, vec2(winW - EditorContext::RIGHT_PANEL_WIDTH, winH - m_ctx.menuBarHeight));
			const vec2 viewMin = glm::min(vpTopLeft, vpBottomRight);
			const vec2 viewMax = glm::max(vpTopLeft, vpBottomRight);

			const bool anchorInView = isPointInAABB(clipboard.anchorWorld, viewMin, viewMax);
			const vec2 step = (m_ctx.gridSnap && m_ctx.gridSize > 0.001f) ? vec2(m_ctx.gridSize) : vec2(1.0f);

			if (anchorInView)
			{
				if (clipboard.fromCut && clipboard.pasteCount == 0)
				{
					deltaOffset = vec2(0.0f);
				}
				else
				{
					const int stepNum = clipboard.fromCut ? clipboard.pasteCount : (clipboard.pasteCount + 1);
					deltaOffset = step * static_cast<float>(stepNum);
				}
			}
			else
			{
				const vec2 baseOffset = getCameraCenterWorld() - clipboard.anchorWorld;
				deltaOffset = baseOffset + step * static_cast<float>(clipboard.pasteCount);
			}
		}

		instantiateSelectionPayload(clipboard.data, deltaOffset);
		++clipboard.pasteCount;
	}

	void SceneOperations::duplicateSelected()
	{
		nlohmann::json payload;
		vec2 anchor(0.0f);
		if (!captureSelectionPayload(payload, anchor))
		{
			return;
		}
		const vec2 step = (m_ctx.gridSnap && m_ctx.gridSize > 0.001f) ? vec2(m_ctx.gridSize) : vec2(1.0f);
		instantiateSelectionPayload(payload, step);
	}

} // namespace WeirdEngine::Tools::SceneEd

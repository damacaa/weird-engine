#pragma once

#include "SceneState.h"
#include "weird-engine/Logger.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <memory>
#include <ostream>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>
#if (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)
#include <cstdlib>
#include <cxxabi.h>
#endif

namespace WeirdEngine
{
	// Controls whether a registered state participates in binary snapshots (.weirdsnap).
	enum class SnapshotMode : uint8_t
	{
		Include, // Default: serialized and restored atomically with binary snapshots.
		Skip	 // Excluded from binary snapshots (e.g. CLI/launch config or non-POD editor state).
	};

	struct SceneStateTag
	{
	};

	struct GlobalStateTag
	{
	};

	namespace internal
	{
		template <typename Tag> inline size_t nextStateTypeId()
		{
			static size_t id = 0;
			return id++;
		}

		template <typename Tag, typename T> size_t getStateTypeId()
		{
			static const size_t id = nextStateTypeId<Tag>();
			return id;
		}

		template <typename T> std::string demangleTypeName()
		{
			const char* rawName = typeid(T).name();
			std::string finalName;
#if (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)
			int status = -4;
			char* demangled = abi::__cxa_demangle(rawName, nullptr, nullptr, &status);
			if (status == 0 && demangled)
			{
				finalName = demangled;
				std::free(demangled);
			}
			else
			{
				finalName = rawName;
				if (demangled)
					std::free(demangled);
			}
#else
			finalName = rawName;
#endif

			if (finalName.starts_with("struct "))
				finalName.erase(0, 7);
			else if (finalName.starts_with("class "))
				finalName.erase(0, 6);

			return finalName;
		}
	} // namespace internal

	// Move-only, type-erased store holding at most one instance per C++ type T.
	// Parameterized by Tag so each state tier (scene, global, future persistent)
	// gets its own dense type-ID space while sharing storage and snapshot logic.
	template <typename Tag> class StateTable
	{
	public:
		StateTable() = default;

		~StateTable()
		{
			clear();
		}

		StateTable(const StateTable&) = delete;
		StateTable& operator=(const StateTable&) = delete;

		StateTable(StateTable&&) noexcept = default;
		StateTable& operator=(StateTable&& other) noexcept
		{
			if (this != &other)
			{
				clear();
				m_entries = std::move(other.m_entries);
				m_creationOrder = std::move(other.m_creationOrder);
				m_names = std::move(other.m_names);
				m_snapshotNames = std::move(other.m_snapshotNames);
			}
			return *this;
		}

		template <typename T, typename... Args>
		std::remove_cvref_t<T>& emplaceWithMode(SnapshotMode snapshotMode, Args&&... args)
		{
			using StateType = std::remove_cvref_t<T>;
			auto holder = std::make_unique<SceneStateHolder<StateType>>(std::forward<Args>(args)...);
			StateType& value = holder->value;

			const size_t id = stateIndex<StateType>();
			if (id >= m_entries.size())
				m_entries.resize(id + 1);

			// Detach previous holder before destroying so ~StateType() sees consistent state.
			auto previousHolder = std::move(m_entries[id].holder);
			m_entries[id].holder = std::move(holder);
			m_entries[id].snapshotMode = snapshotMode;

			std::erase(m_creationOrder, id);
			m_creationOrder.push_back(id);
			cacheName<StateType>(id);

			previousHolder.reset();
			return value;
		}

		template <typename T, typename... Args> std::remove_cvref_t<T>& emplace(Args&&... args)
		{
			return emplaceWithMode<T>(SnapshotMode::Include, std::forward<Args>(args)...);
		}

		template <typename T> std::remove_reference_t<T>* get()
		{
			using StateType = std::remove_cvref_t<T>;
			const size_t id = stateIndex<StateType>();
			if (id >= m_entries.size() || !m_entries[id].holder)
				return nullptr;
			return &static_cast<SceneStateHolder<StateType>*>(m_entries[id].holder.get())->value;
		}

		template <typename T> const std::remove_reference_t<T>* get() const
		{
			using StateType = std::remove_cvref_t<T>;
			const size_t id = stateIndex<StateType>();
			if (id >= m_entries.size() || !m_entries[id].holder)
				return nullptr;
			return &static_cast<const SceneStateHolder<StateType>*>(m_entries[id].holder.get())->value;
		}

		template <typename T> bool has() const
		{
			const size_t id = stateIndex<T>();
			return id < m_entries.size() && m_entries[id].holder != nullptr;
		}

		template <typename T> SnapshotMode getSnapshotMode() const
		{
			const size_t id = stateIndex<T>();
			if (id >= m_entries.size() || !m_entries[id].holder)
				return SnapshotMode::Include;
			return m_entries[id].snapshotMode;
		}

		template <typename T> void remove()
		{
			const size_t id = stateIndex<T>();
			if (id < m_entries.size() && m_entries[id].holder)
			{
				auto holder = std::move(m_entries[id].holder);
				std::erase(m_creationOrder, id);
				holder.reset();
			}
		}

		// Destroys all stored states in reverse creation order (LIFO).
		void clear()
		{
			auto order = std::move(m_creationOrder);
			m_creationOrder.clear();
			for (auto it = order.rbegin(); it != order.rend(); ++it)
			{
				const size_t id = *it;
				if (id < m_entries.size() && m_entries[id].holder)
				{
					auto holder = std::move(m_entries[id].holder);
					holder.reset();
				}
			}
			m_entries.clear();
			m_names.clear();
			m_snapshotNames.clear();
		}

		bool empty() const noexcept
		{
			return m_creationOrder.empty();
		}

		size_t count() const noexcept
		{
			return m_creationOrder.size();
		}

		std::string getName(size_t typeId) const
		{
			auto it = m_names.find(typeId);
			if (it != m_names.end())
				return it->second;
			return "Unknown";
		}

		bool canSerializeSnapshot() const
		{
			for (const auto& entry : m_entries)
			{
				if (entry.holder && entry.snapshotMode == SnapshotMode::Include &&
					!entry.holder->isSnapshotSerializable())
				{
					return false;
				}
			}
			return true;
		}

		void collectUnsupportedSnapshotTypes(const char* label, std::vector<std::string>& out) const
		{
			for (size_t i = 0; i < m_entries.size(); ++i)
			{
				if (m_entries[i].holder && m_entries[i].snapshotMode == SnapshotMode::Include &&
					!m_entries[i].holder->isSnapshotSerializable())
				{
					auto it = m_snapshotNames.find(i);
					const std::string& typeName = (it != m_snapshotNames.end()) ? it->second : std::string("Unknown");
					out.push_back(std::string(label) + " '" + typeName + "'");
				}
			}
		}

		bool serializeBinary(std::ostream& os) const
		{
			uint32_t validStateCount = 0;
			for (const auto& entry : m_entries)
			{
				if (entry.holder && entry.snapshotMode == SnapshotMode::Include)
					++validStateCount;
			}
			os.write(reinterpret_cast<const char*>(&validStateCount), sizeof(validStateCount));

			for (size_t i = 0; i < m_entries.size(); ++i)
			{
				if (!m_entries[i].holder || m_entries[i].snapshotMode != SnapshotMode::Include)
					continue;

				const std::string& name = m_snapshotNames.at(i);
				uint32_t nameLen = static_cast<uint32_t>(name.size());
				os.write(reinterpret_cast<const char*>(&nameLen), sizeof(nameLen));
				os.write(name.data(), nameLen);

				m_entries[i].holder->serializeBinary(os);
			}
			return static_cast<bool>(os);
		}

		bool deserializeToBuffers(std::istream& is, std::unordered_map<ISceneState*, std::vector<uint8_t>>& outBuffers,
								  const char* label) const
		{
			constexpr uint32_t MAX_NAME_LEN = 1024;
			constexpr uint32_t MAX_STATE_COUNT = 1000;

			uint32_t stateCount = 0;
			if (!readOrFail(is, &stateCount, sizeof(stateCount)))
			{
				return false;
			}
			if (stateCount > MAX_STATE_COUNT)
			{
				Logger::error(std::string("[Registry] Snapshot ") + label +
							  " count exceeds limit: " + std::to_string(stateCount));
				return false;
			}

			for (uint32_t i = 0; i < stateCount; ++i)
			{
				uint32_t nameLen = 0;
				if (!readOrFail(is, &nameLen, sizeof(nameLen)))
				{
					return false;
				}
				if (nameLen > MAX_NAME_LEN)
				{
					Logger::error(std::string("[Registry] ") + label +
								  " name length exceeds limit: " + std::to_string(nameLen));
					return false;
				}

				std::string name(nameLen, '\0');
				if (!readOrFail(is, name.data(), nameLen))
				{
					return false;
				}

				const Entry* matchedEntry = nullptr;
				for (size_t s = 0; s < m_entries.size(); ++s)
				{
					if (m_entries[s].holder && m_snapshotNames.at(s) == name)
					{
						matchedEntry = &m_entries[s];
						break;
					}
				}

				if (matchedEntry && matchedEntry->snapshotMode == SnapshotMode::Include)
				{
					ISceneState* targetState = matchedEntry->holder.get();
					if (outBuffers.contains(targetState))
					{
						Logger::error(std::string("[Registry] Duplicate ") + label + " block for '" + name +
									  "' in snapshot.");
						return false;
					}
					std::vector<uint8_t> tempBuffer;
					if (!targetState->deserializeToBuffer(is, targetState->getStateSize(), tempBuffer))
					{
						Logger::error(std::string("[Registry] Failed to deserialize ") + label + " '" + name + "'.");
						return false;
					}
					outBuffers[targetState] = std::move(tempBuffer);
				}
				else
				{
					if (!matchedEntry)
					{
						Logger::warning(std::string("[Registry] ") + label + " '" + name +
										"' not registered in scene. Skipping its data.");
					}
					uint32_t elemSize = 0;
					if (!readOrFail(is, &elemSize, sizeof(elemSize)))
						return false;
					if (elemSize > 0)
					{
						is.ignore(static_cast<std::streamsize>(elemSize));
						if (static_cast<uint64_t>(is.gcount()) != elemSize)
							return false;
					}
				}
			}

			return true;
		}

		static void applyBuffers(const std::unordered_map<ISceneState*, std::vector<uint8_t>>& buffers)
		{
			for (const auto& [state, buf] : buffers)
			{
				state->applyBuffer(buf);
			}
		}

	private:
		struct Entry
		{
			std::unique_ptr<ISceneState> holder;
			SnapshotMode snapshotMode = SnapshotMode::Include;
		};

		template <typename T> static size_t stateIndex()
		{
			return internal::getStateTypeId<Tag, std::remove_cvref_t<T>>();
		}

		template <typename T> void cacheName(size_t id)
		{
			if (m_names.find(id) != m_names.end())
				return;
			const std::string fullName = internal::demangleTypeName<T>();
			m_snapshotNames[id] = fullName;
			const size_t colonPos = fullName.rfind("::");
			m_names[id] = colonPos == std::string::npos ? fullName : fullName.substr(colonPos + 2);
		}

		std::vector<Entry> m_entries;
		std::vector<size_t> m_creationOrder;
		std::unordered_map<size_t, std::string> m_names;
		std::unordered_map<size_t, std::string> m_snapshotNames;
	};
} // namespace WeirdEngine

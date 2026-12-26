#pragma once

#include <memory>
#include <mutex>
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <string>
#include <utility>
#include <vector>

namespace WeirdEngine::Tools::Shared
{
	struct DialogFilterSpec
	{
		std::string name;
		std::string pattern;
	};

	template <typename TagT = int> class AsyncFileDialogQueue
	{
	public:
		struct Result
		{
			TagT tag{};
			std::string path;
			std::string context;
			bool cancelled = false;
			bool error = false;
			std::string errorMessage;
		};

		AsyncFileDialogQueue()
			: m_state(std::make_shared<QueueState>())
		{
		}

		~AsyncFileDialogQueue()
		{
			if (m_state)
			{
				std::lock_guard<std::mutex> lock(m_state->mutex);
				m_state->alive = false;
			}
		}

		AsyncFileDialogQueue(const AsyncFileDialogQueue&) = delete;
		AsyncFileDialogQueue& operator=(const AsyncFileDialogQueue&) = delete;

		AsyncFileDialogQueue(AsyncFileDialogQueue&& other) noexcept
			: m_state(std::move(other.m_state))
		{
		}

		AsyncFileDialogQueue& operator=(AsyncFileDialogQueue&& other) noexcept
		{
			if (this != &other)
			{
				if (m_state)
				{
					std::lock_guard<std::mutex> lock(m_state->mutex);
					m_state->alive = false;
				}
				m_state = std::move(other.m_state);
			}
			return *this;
		}

		void openFile(TagT tag, const std::vector<DialogFilterSpec>& filters, const std::string& defaultLocation = "",
					  std::string context = "", SDL_Window* window = nullptr)
		{
			Request* req = makeRequest(tag, filters, std::move(context));
			SDL_ShowOpenFileDialog(onCallback, req, window, req->sdlFilters.empty() ? nullptr : req->sdlFilters.data(),
								   static_cast<int>(req->sdlFilters.size()),
								   defaultLocation.empty() ? nullptr : defaultLocation.c_str(), false);
		}

		void saveFile(TagT tag, const std::vector<DialogFilterSpec>& filters, const std::string& defaultLocation = "",
					  std::string context = "", SDL_Window* window = nullptr)
		{
			Request* req = makeRequest(tag, filters, std::move(context));
			SDL_ShowSaveFileDialog(onCallback, req, window, req->sdlFilters.empty() ? nullptr : req->sdlFilters.data(),
								   static_cast<int>(req->sdlFilters.size()),
								   defaultLocation.empty() ? nullptr : defaultLocation.c_str());
		}

		template <typename ShowFolderFn>
		void openFolderWith(TagT tag, ShowFolderFn&& showFolderFn, std::string context = "")
		{
			Request* req = makeRequest(tag, {}, std::move(context));
			showFolderFn(&AsyncFileDialogQueue::onCallback, req);
		}

		std::vector<Result> drain()
		{
			std::vector<Result> out;
			if (!m_state)
			{
				return out;
			}
			std::lock_guard<std::mutex> lock(m_state->mutex);
			out.swap(m_state->results);
			return out;
		}

	private:
		struct QueueState
		{
			std::mutex mutex;
			bool alive = true;
			std::vector<Result> results;
		};

		struct Request
		{
			std::weak_ptr<QueueState> state;
			TagT tag{};
			std::string context;
			std::vector<DialogFilterSpec> filterStorage;
			std::vector<SDL_DialogFileFilter> sdlFilters;
		};

		Request* makeRequest(TagT tag, const std::vector<DialogFilterSpec>& filters, std::string context)
		{
			auto req = std::make_unique<Request>();
			req->state = m_state;
			req->tag = tag;
			req->context = std::move(context);
			req->filterStorage = filters;
			req->sdlFilters.reserve(req->filterStorage.size());
			for (const auto& f : req->filterStorage)
			{
				req->sdlFilters.push_back({f.name.c_str(), f.pattern.c_str()});
			}
			return req.release();
		}

		static void SDLCALL onCallback(void* userdata, const char* const* filelist, int /*filter*/)
		{
			std::unique_ptr<Request> req(static_cast<Request*>(userdata));
			if (!req)
			{
				return;
			}

			std::shared_ptr<QueueState> state = req->state.lock();
			if (!state)
			{
				return;
			}

			Result res;
			res.tag = req->tag;
			res.context = std::move(req->context);
			if (!filelist)
			{
				res.error = true;
				res.cancelled = true;
				const char* err = SDL_GetError();
				if (err != nullptr)
				{
					res.errorMessage = err;
				}
			}
			else if (!*filelist)
			{
				res.cancelled = true;
			}
			else
			{
				res.path = *filelist;
			}

			std::lock_guard<std::mutex> lock(state->mutex);
			if (state->alive)
			{
				state->results.push_back(std::move(res));
			}
		}

		std::shared_ptr<QueueState> m_state;
	};
} // namespace WeirdEngine::Tools::Shared

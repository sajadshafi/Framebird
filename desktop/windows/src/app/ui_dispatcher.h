#pragma once

#include <windows.h>

#include <deque>
#include <functional>
#include <mutex>

namespace framebird::app {

// Runs closures on the UI thread by posting a message to the main window.
class UiDispatcher {
public:
    static constexpr UINT kMessage = WM_APP + 1;

    void attach(HWND window) {
        std::scoped_lock lock(mutex_);
        window_ = window;
    }

    // Safe from any thread. Dropped if no window is attached yet.
    void post(std::function<void()> task) {
        std::scoped_lock lock(mutex_);
        if (!window_) {
            return;
        }
        const bool was_empty = tasks_.empty();
        tasks_.push_back(std::move(task));
        if (was_empty) {
            PostMessageW(window_, kMessage, 0, 0);
        }
    }

    // Called by the window procedure on kMessage.
    void drain() {
        std::deque<std::function<void()>> tasks;
        {
            std::scoped_lock lock(mutex_);
            tasks.swap(tasks_);
        }
        for (auto& task : tasks) {
            task();
        }
    }

private:
    std::mutex mutex_;
    HWND window_ = nullptr;
    std::deque<std::function<void()>> tasks_;
};

} // namespace framebird::app

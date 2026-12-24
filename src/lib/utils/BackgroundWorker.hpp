//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>

namespace fbide {

/**
 * Does work on a background thread, one after the other in the order given, and hands each result
 * to the UI thread.
 *
 * The work must not use what the UI thread may change meanwhile. Give it copies, or things that
 * nobody touches until `done` is called.
 *
 * **Threading:** create, use and destroy it on the UI thread.
 */
class BackgroundWorker final {
public:
    NO_COPY_AND_MOVE(BackgroundWorker)
    BackgroundWorker() = default;

    /// Waits for the work that runs now. Forgets the rest, and every `done` that wasn't called yet.
    ~BackgroundWorker();

    /// Do `work` in the background. `done` gets the result of it from the event loop. An exception
    /// is thrown again there.
    template<std::invocable Work, typename Done>
    void run(Work work, Done done) {
        using Result = std::invoke_result_t<Work&>;
        auto task = std::make_shared<std::packaged_task<Result()>>(std::move(work));
        add([this, task, done = std::move(done)] {
            (*task)();
            m_ui.CallAfter([task, done] { done(task->get_future().get()); });
        });
    }

private:
    void add(std::function<void()> work);
    /// What the thread does.
    void loop();

    wxEvtHandler m_ui; ///< Calls every `done`. When it goes, so do those that wait.
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::function<void()>> m_waiting; ///< Guarded by `m_mutex`, like the next one.
    bool m_isClosing = false;
    std::thread m_thread; ///< Started with the first work.
};

} // namespace fbide

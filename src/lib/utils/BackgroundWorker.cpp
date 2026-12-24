//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BackgroundWorker.hpp"
using namespace fbide;

BackgroundWorker::~BackgroundWorker() {
    {
        const std::lock_guard lock { m_mutex };
        m_isClosing = true;
        m_waiting.clear();
    }
    m_wake.notify_one();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void BackgroundWorker::add(std::function<void()> work) {
    {
        const std::lock_guard lock { m_mutex };
        m_waiting.push_back(std::move(work));
    }
    if (!m_thread.joinable()) {
        m_thread = std::thread([this] { loop(); });
    }
    m_wake.notify_one();
}

void BackgroundWorker::loop() {
    std::unique_lock lock { m_mutex };
    while (true) {
        m_wake.wait(lock, [this] { return m_isClosing || !m_waiting.empty(); });
        if (m_isClosing) {
            return;
        }
        const auto work = std::move(m_waiting.front());
        m_waiting.pop_front();
        lock.unlock();
        work();
        lock.lock();
    }
}

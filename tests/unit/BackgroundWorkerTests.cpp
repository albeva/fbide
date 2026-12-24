//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "pch.hpp"
#include <chrono>
#include <gtest/gtest.h>
#include "utils/BackgroundWorker.hpp"

using namespace fbide;

namespace {

/// Do what the event loop does, until `done`.
template<typename F>
auto waitFor(F done) -> bool {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        wxMilliSleep(1);
        wxTheApp->ProcessPendingEvents();
    }
    return true;
}

TEST(BackgroundWorkerTests, WorksInOrderAndAnswersOnTheCallingThread) {
    const auto caller = std::this_thread::get_id();
    BackgroundWorker worker;
    std::vector<int> results;
    for (int number = 0; number < 100; number++) {
        worker.run(
            [number, caller] { return std::this_thread::get_id() != caller ? number : -1; },
            [&, caller](const int result) {
                EXPECT_EQ(std::this_thread::get_id(), caller);
                results.push_back(result);
            }
        );
    }
    EXPECT_TRUE(results.empty());
    ASSERT_TRUE(waitFor([&] { return results.size() == 100; }));
    EXPECT_TRUE(std::ranges::equal(results, std::views::iota(0, 100)));
}

TEST(BackgroundWorkerTests, NoAnswerAfterTheEnd) {
    std::atomic_bool isStarted = false;
    std::atomic_int worked = 0;
    int answers = 0;
    {
        BackgroundWorker worker;
        for (int count = 0; count < 3; count++) {
            worker.run(
                [&] {
                    isStarted = true;
                    wxMilliSleep(50);
                    return ++worked;
                },
                [&](int) { answers++; }
            );
        }
        while (!isStarted) {
            wxMilliSleep(1);
        }
    }
    EXPECT_EQ(worked, 1); // it waited for that
    wxTheApp->ProcessPendingEvents();
    EXPECT_EQ(answers, 0);
}

TEST(BackgroundWorkerTests, ExceptionsArriveWithTheAnswer) {
    BackgroundWorker worker;
    bool isAnswered = false;
    worker.run([]() -> int { throw std::runtime_error("problem"); }, [&](int) { isAnswered = true; });
    worker.run([] { return 1; }, [&](int) { isAnswered = true; });
    // The application would handle it, see `wxAppConsoleBase::OnExceptionInMainLoop`.
    EXPECT_TRUE(waitFor([&] { return isAnswered; }));
}

} // namespace

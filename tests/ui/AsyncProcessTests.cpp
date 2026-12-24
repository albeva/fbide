//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <wx/evtloop.h>
#include <wx/stdpaths.h>
#include <gtest/gtest.h>
#include "compiler/AsyncProcess.hpp"
using namespace fbide;

/// Runs this program as a child process, see `writeOutput` in uimain.cpp.
class AsyncProcessTests : public ::testing::Test {
protected:
    void SetUp() override {
        m_done = wxFileName::CreateTempFileName("fbide-process");
        wxRemoveFile(m_done);
    }

    void TearDown() override {
        if (wxFileExists(m_done)) {
            wxRemoveFile(m_done);
        }
    }

    /// The command that writes `count` lines to each stream.
    [[nodiscard]] auto writer(const int count) const -> wxString {
        return wxString::Format(R"("%s" --write-output %d "%s")", wxStandardPaths::Get().GetExecutablePath(), count, m_done);
    }

    auto start(const wxString& command) -> AsyncProcess* {
        return AsyncProcess::exec(command, wxEmptyString, true, [this](ProcessResult result) {
            m_calls++;
            m_result = std::move(result);
        });
    }

    template<typename F>
    auto pumpUntil(F done, const int timeoutMs = 20000) -> bool {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!done()) {
            if (std::chrono::steady_clock::now() >= end) {
                return false;
            }
            if (m_loop.Pending()) {
                m_loop.Dispatch();
            } else {
                wxMilliSleep(1);
            }
            wxTheApp->ProcessPendingEvents();
        }
        return true;
    }

    void pump(const int ms) {
        pumpUntil([] { return false; }, ms);
    }

    wxEventLoop m_loop;
    wxEventLoopActivator m_active { &m_loop };
    wxString m_done; ///< File that the child creates when it could write everything.
    int m_calls = 0;
    ProcessResult m_result;
};

TEST_F(AsyncProcessTests, ReadsMoreThanAPipeHolds) {
    constexpr int kCount = 10000; // about 250 KB in each stream
    ASSERT_NE(start(writer(kCount)), nullptr);
    ASSERT_TRUE(pumpUntil([&] { return m_calls > 0; }));
    EXPECT_TRUE(m_result.launched);
    EXPECT_EQ(m_result.exitCode, 7);
    ASSERT_EQ(m_result.output.size(), (2U * kCount) + 1);
    const auto line = [](const char* stream, const int number) {
        return wxString::Format("%s %d ", stream, number) + wxString::FromUTF8("gr\xC3\xBC\xC3\x9F \xE6\x97\xA5\xE6\x9C\xAC");
    };
    for (std::size_t i = 0; i < kCount; i++) {
        ASSERT_EQ(m_result.output[i], line("out", static_cast<int>(i) + 1));
        ASSERT_EQ(m_result.output[i + kCount + 1], line("err", static_cast<int>(i) + 1));
    }
    EXPECT_EQ(m_result.output[kCount], "no line end");
    pump(50);
    EXPECT_EQ(m_calls, 1);
}

TEST_F(AsyncProcessTests, DetachedProcessCanStillFinish) {
    auto* process = start(writer(10000));
    ASSERT_NE(process, nullptr);
    process->detach();
    EXPECT_TRUE(pumpUntil([&] { return wxFileExists(m_done); }));
    pump(200); // it ends now
    EXPECT_EQ(m_calls, 0);
}

TEST_F(AsyncProcessTests, KilledWhileItWrites) {
    auto* process = start(writer(0));
    ASSERT_NE(process, nullptr);
    pump(200);
    EXPECT_EQ(m_calls, 0);
    process->kill();
    ASSERT_TRUE(pumpUntil([&] { return m_calls > 0; }));
    EXPECT_NE(m_result.exitCode, 0);
    ASSERT_FALSE(m_result.output.empty());
    EXPECT_TRUE(m_result.output[0].StartsWith("out 1 "));
}

#ifdef __WXMSW__
TEST_F(AsyncProcessTests, KillEndsTheChildrenToo) {
    // The child would create the file after two seconds.
    auto* process = start("cmd /C \"cmd /C \"ping -n 3 127.0.0.1 >nul & echo x >" + m_done + "\"\"");
    ASSERT_NE(process, nullptr);
    pump(500);
    const auto started = std::chrono::steady_clock::now();
    process->kill();
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::milliseconds(100)); // doesn't wait
    ASSERT_TRUE(pumpUntil([&] { return m_calls > 0; }, 1000));
    EXPECT_NE(m_result.exitCode, 0);
    pump(2500);
    EXPECT_FALSE(wxFileExists(m_done));
}

TEST_F(AsyncProcessTests, DescendantThatKeepsThePipeOpenIsNotAwaited) {
    ASSERT_NE(start(R"(cmd /C "echo first& start /B ping -n 5 127.0.0.1")"), nullptr);
    ASSERT_TRUE(pumpUntil([&] { return m_calls > 0; }, 2500));
    ASSERT_FALSE(m_result.output.empty());
    EXPECT_EQ(m_result.output[0], "first");
}
#endif

TEST_F(AsyncProcessTests, ProgramThatDoesNotExist) {
    EXPECT_EQ(start("this-program-does-not-exist-anywhere"), nullptr);
    EXPECT_EQ(m_calls, 1);
    EXPECT_FALSE(m_result.launched);
}

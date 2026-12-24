//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include <chrono>
#include <filesystem>
#include <wx/app.h>
#include <wx/evtloop.h>
#include <gtest/gtest.h>
#include "analyses/lexer/StyleLexer.hpp"
#include "app/App.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"

namespace fbide {

/// `App` instance for `Context` to refer to. Constructing any wxApp takes over
/// `wxTheApp`, so hand that straight back to the test runner's own app.
class ScopedApp final {
public:
    NO_COPY_AND_MOVE(ScopedApp)
    ScopedApp()
    : m_runner(wxApp::GetInstance())
    , m_app(std::make_unique<App>()) {
        wxApp::SetInstance(m_runner);
    }
    ~ScopedApp() {
        m_app.reset();
        wxApp::SetInstance(m_runner);
    }
    [[nodiscard]] auto get() -> App& { return *m_app; }

private:
    wxAppConsole* m_runner;
    std::unique_ptr<App> m_app;
};

/// Runs a test in the whole IDE: main frame, open documents and the
/// intellisense worker. The test-owned resources are too minimal for the main
/// frame (no menu labels), so run on a private copy of the shipped ones —
/// private because closing the frame saves config and file history.
class IdeTest : public testing::Test {
protected:
    void SetUp() override {
        createContext();
        m_ctx->getUIManager().createMainFrame();
    }

    /// All that a command without a window has.
    void createContext() {
        m_dir = std::filesystem::temp_directory_path() / ("fbide-ui-tests-" + std::to_string(wxGetProcessId()));
        std::filesystem::remove_all(m_dir);
        std::filesystem::create_directories(m_dir);
        std::filesystem::copy(std::filesystem::path(FBIDE_SHIPPED_RESOURCES_DIR) / "ide", m_dir / "ide", std::filesystem::copy_options::recursive);
        // Without the sentinel everything is written inside the copy, never to
        // the user's own FBIde settings.
        std::filesystem::remove(m_dir / "ide" / "READONLY");

        m_ctx = std::make_unique<Context>(m_app.get(), toWxString(m_dir), wxString {}, "config_win.ini");
        auto& config = m_ctx->getConfigManager().config();
        config["editor"]["autoReload"] = false; // no file system watcher
        config["window"]["width"] = 800;
        config["window"]["height"] = 600;
        lexer::setFbKeywords(m_ctx->getConfigManager().keywords().at("groups"));
    }

    void TearDown() override {
        if (m_ctx != nullptr && m_ctx->getUIManager().getMainFrame() != nullptr) {
            m_ctx->getUIManager().getMainFrame()->Close();
            pump(50);
        }
        m_ctx.reset();
        std::filesystem::remove_all(m_dir);
    }

    /// Dispatch events by hand until `done` or the timeout. A repaint loop
    /// keeps the queue full forever, so neither `wxYield` nor a wxTimer would
    /// ever get to end the wait.
    template<typename F>
    auto pumpUntil(F done, const int timeoutMs = 5000) -> bool {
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
            m_loop.ProcessIdle();
        }
        return true;
    }

    void pump(const int ms) {
        pumpUntil([] { return false; }, ms);
    }

    ScopedApp m_app;
    wxEventLoop m_loop;
    wxEventLoopActivator m_active { &m_loop };
    std::filesystem::path m_dir;
    std::unique_ptr<Context> m_ctx;
};

} // namespace fbide

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <wx/app.h>
#include <wx/frame.h>
#include <wx/log.h>
#include <gtest/gtest.h>

namespace {
// GUI test harness. Uses wxApp (not wxAppConsole) so wx GUI controls
// (wxStyledTextCtrl, etc.) can be instantiated with a real wx parent.
// A hidden top-level wxFrame is created in OnInit and reachable from
// tests via wxTheApp->GetTopWindow().
class UiTestApp final : public wxApp {
public:
    auto OnInit() -> bool override {
        return true;
    }

private:
    wxFrame* m_frame = nullptr;
};
} // namespace
wxIMPLEMENT_APP_NO_MAIN(UiTestApp);

class WxTestEnvironment : public ::testing::Environment {
public:
    void SetUp() override {
        int argc = 0;
        wxEntryStart(argc, static_cast<char**>(nullptr));
        if (!wxTheApp || !wxTheApp->CallOnInit()) {
            throw std::runtime_error("wxWidgets init failed");
        }
        // Silence wxWidgets logging for the whole test run: no stderr noise
        // and no modal wxLogGui dialogs that would block the
        // wxUIActionSimulator input pump.
        wxLog::EnableLogging(false);
    }

    void TearDown() override {
        wxTheApp->OnExit();
        wxEntryCleanup();
    }
};

// Plays the part of a compiler for the tests of AsyncProcess: writes `count` lines
// to each of stdout and stderr, in turns, and creates the file `done` at the end.
// With a count of 0 it never stops.
auto writeOutput(const int count, const char* done) -> int {
    for (int line = 1; count == 0 || line <= count; line++) {
        std::fprintf(stdout, "out %d gr\xC3\xBC\xC3\x9F \xE6\x97\xA5\xE6\x9C\xAC\n", line);
        std::fprintf(stderr, "err %d gr\xC3\xBC\xC3\x9F \xE6\x97\xA5\xE6\x9C\xAC\n", line);
    }
    std::fputs("no line end", stdout);
    std::ofstream { done } << "done";
    return 7;
}

auto main(int argc, char** argv) -> int {
    if (argc == 4 && std::string_view(argv[1]) == "--write-output") {
        return writeOutput(std::atoi(argv[2]), argv[3]);
    }
    ::testing::InitGoogleTest(&argc, argv);
    ::testing::AddGlobalTestEnvironment(new WxTestEnvironment);
    return RUN_ALL_TESTS();
}

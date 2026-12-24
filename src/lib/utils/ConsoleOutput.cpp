//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ConsoleOutput.hpp"
#ifdef __WXMSW__
#include <windows.h>
#endif
using namespace fbide;

namespace {

#ifdef __WXMSW__
/// Where FBIde has left the cursor of the console. Empty before it writes there.
std::optional<COORD> lastCursor;
/// Whether the cursor was elsewhere before FBIde wrote again, as the user has typed something.
bool hasMoved = false;

/// The console that `handle` writes to has its cursor there. Empty when it isn't a console.
auto getCursor(const HANDLE handle) -> std::optional<COORD> {
    CONSOLE_SCREEN_BUFFER_INFO info {};
    if (GetConsoleScreenBufferInfo(handle, &info) == 0) {
        return std::nullopt;
    }
    return info.dwCursorPosition;
}

/// Set `hasMoved` when the cursor isn't at `lastCursor` any more.
void checkCursor(const HANDLE handle) {
    const auto cursor = getCursor(handle);
    if (cursor && lastCursor && (cursor->X != lastCursor->X || cursor->Y != lastCursor->Y)) {
        hasMoved = true;
    }
}

/// Input for the console: Enter goes down or up.
auto makeEnter(const bool isDown) -> INPUT_RECORD {
    INPUT_RECORD event {};
    event.EventType = KEY_EVENT;
    event.Event.KeyEvent.bKeyDown = isDown ? TRUE : FALSE;
    event.Event.KeyEvent.wRepeatCount = 1;
    event.Event.KeyEvent.wVirtualKeyCode = VK_RETURN;
    event.Event.KeyEvent.uChar.UnicodeChar = L'\r';
    return event;
}

/// Inject a synthetic Enter into the parent console's input queue. Workaround
/// for the `/SUBSYSTEM:WINDOWS` UX wart: the shell doesn't wait for a GUI
/// child, so it prints its next prompt immediately and our AttachConsole +
/// WriteFile output prints on top of it. Posting Enter makes the shell consume
/// the (empty) line and redraw a fresh prompt below our text. Skipped when
/// stdin isn't a console (e.g. piped/redirected).
void pokeParentConsole() {
    const HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if (hIn == nullptr || hIn == INVALID_HANDLE_VALUE) {
        return;
    }
    if (GetFileType(hIn) != FILE_TYPE_CHAR) {
        return;
    }
    const std::array events { makeEnter(true), makeEnter(false) };
    DWORD written = 0;
    WriteConsoleInputW(hIn, events.data(), static_cast<DWORD>(events.size()), &written);
}
#endif

#ifdef __WXMSW__
/// Write `utf8` to `handle` when that is a console. Bytes would show there in its code page, which
/// is hardly ever UTF-8.
auto writeToConsole(const HANDLE handle, const std::string& utf8) -> bool {
    DWORD mode = 0;
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE || GetConsoleMode(handle, &mode) == 0) {
        return false;
    }
    checkCursor(handle);
    const auto text = wxString::FromUTF8(utf8).ToStdWstring();
    constexpr std::size_t kChunk = 8192; // older versions of Windows refuse more than 64 KB
    for (std::size_t start = 0; start < text.length(); start += kChunk) {
        const auto count = static_cast<DWORD>(std::min(kChunk, text.length() - start));
        DWORD written = 0;
        if (WriteConsoleW(handle, text.data() + start, count, &written, nullptr) == 0) {
            return false;
        }
    }
    lastCursor = getCursor(handle);
    return true;
}
#endif

/// Write `utf8` verbatim to the host's stdout/stderr. Goes through the raw OS
/// handle on Windows because `/SUBSYSTEM:WINDOWS` builds don't have CRT-bound
/// streams even when the shell redirects. If no handle is attached (Explorer
/// launch with no parent console), attach to the parent and retry, then poke an
/// Enter so the shell redraws its prompt.
void writeBytes(const std::string& utf8, const bool toStderr, [[maybe_unused]] const bool isText = true) {
#ifdef __WXMSW__
    const DWORD stdHandle = toStderr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
    auto write = [&](const HANDLE h) {
        if (isText && writeToConsole(h, utf8)) {
            return true;
        }
        DWORD written = 0;
        return h != nullptr && h != INVALID_HANDLE_VALUE
            && WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr) != 0;
    };
    if (write(GetStdHandle(stdHandle))) {
        return;
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS) != 0) {
        write(GetStdHandle(stdHandle));
        pokeParentConsole();
    }
#else
    auto& stream = toStderr ? std::cerr : std::cout;
    stream << utf8;
    stream.flush();
#endif
}

} // namespace

void ConsoleOutput::attach() {
#ifdef __WXMSW__
    constexpr std::array kinds { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    std::array<HANDLE, kinds.size()> before {};
    std::ranges::transform(kinds, before.begin(), GetStdHandle);
    if (AttachConsole(ATTACH_PARENT_PROCESS) == 0) {
        return;
    }
    // That may have replaced all three.
    for (std::size_t index = 0; index < kinds.size(); index++) {
        const auto handle = before[index];
        DWORD mode = 0;
        const bool isRedirected = handle != nullptr && handle != INVALID_HANDLE_VALUE
                               && GetFileType(handle) != FILE_TYPE_UNKNOWN && GetConsoleMode(handle, &mode) == 0;
        if (isRedirected) {
            SetStdHandle(kinds[index], handle);
        }
    }
#endif
}

void ConsoleOutput::ignoreOthers() {
#ifdef __WXMSW__
    hasMoved = false;
#endif
}

void ConsoleOutput::restorePrompt() {
#ifdef __WXMSW__
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(input, &mode) == 0 || GetConsoleMode(output, &mode) == 0) {
        return;
    }
    // Enter would run a command that is only half typed, or go to what the user has started meanwhile.
    checkCursor(output);
    if (hasMoved) {
        return;
    }
    // In a batch file the shell waits, and the next program would get it. A shell with a prompt takes all
    // input at once, and ignores a key that goes up.
    constexpr int kMaxWaitMs = 200;
    constexpr int kPollMs = 10;
    const auto probe = makeEnter(false);
    DWORD count = 0;
    WriteConsoleInputW(input, &probe, 1, &count);
    for (int waited = 0; GetNumberOfConsoleInputEvents(input, &count) != 0 && count > 0; waited += kPollMs) {
        if (waited >= kMaxWaitMs) {
            return;
        }
        Sleep(kPollMs);
    }
    const std::array events { makeEnter(true), makeEnter(false) };
    WriteConsoleInputW(input, events.data(), static_cast<DWORD>(events.size()), &count);
#endif
}

void ConsoleOutput::write(const wxString& text) {
    writeBytes(text.ToStdString(wxConvUTF8), /*toStderr=*/false);
}

void ConsoleOutput::writeRaw(const std::string_view bytes) {
    writeBytes(std::string { bytes }, /*toStderr=*/false, /*isText=*/false);
}

void ConsoleOutput::writeLine(const wxString& text) {
    writeBytes(text.ToStdString(wxConvUTF8) + '\n', /*toStderr=*/false);
}

void ConsoleOutput::writeError(const wxString& text) {
    writeBytes(text.ToStdString(wxConvUTF8) + '\n', /*toStderr=*/true);
}

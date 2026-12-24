//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {

/// Stdout / stderr for the GUI-subsystem (`/SUBSYSTEM:WINDOWS`) build, which has
/// no CRT-bound `std::cout` / `std::cerr` wired to the launching shell. Writes go
/// through the raw OS handle on Windows and, when the process was started without
/// a console (an Explorer launch), attach to the parent console first.
class ConsoleOutput final {
public:
    /// Attach to the console that FBIde was started from now, so that the programs that it starts can
    /// use it too. Leaves alone what is redirected to a file or a pipe. Does nothing except on Windows.
    static void attach();
    /// Have the shell show a new prompt below the output, after `attach` and once all is written. On Windows
    /// it doesn't wait for FBIde, so its last prompt is above. Does nothing if it waits, if the user has typed
    /// something since FBIde wrote first, or elsewhere.
    static void restorePrompt();
    /// What others have written to the console, or the user typed, is not for the shell but for a program
    /// that FBIde has started. For `restorePrompt`.
    static void ignoreOthers();
    /// Write `text` to stdout verbatim — no trailing newline.
    static void write(const wxString& text);
    /// Write `bytes` to stdout as-is, no re-encoding — for output already
    /// encoded in a specific text encoding (e.g. `fbide format`).
    static void writeRaw(std::string_view bytes);
    /// Write `text` to stdout followed by a newline.
    static void writeLine(const wxString& text);
    /// Write `text` to stderr followed by a newline.
    static void writeError(const wxString& text);
};

} // namespace fbide

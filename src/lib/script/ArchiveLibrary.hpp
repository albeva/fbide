//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide {
namespace script {
    class Environment;
}

/// `Zip` and `Unzip` for scripts. They aren't in the library of the engine, as
/// wxWidgets does the work.
void addArchiveLibrary(script::Environment& environment);

} // namespace fbide

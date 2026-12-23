//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {
class Environment;

/// Text, conversion, maths, time and system. Touches no files.
void addCoreLibrary(Environment& environment);

/// Files, folders and paths, with everything the user is allowed to do.
void addFileLibrary(Environment& environment);

/// Starting other programs. `Open Pipe` also needs the file library.
void addProcessLibrary(Environment& environment);

} // namespace fbide::script

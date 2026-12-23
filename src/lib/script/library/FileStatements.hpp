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

/// `Open`, `Print #` and the other statements for open files, and functions
/// such as `Eof` that go with them. Part of the file library.
void addFileStatements(Environment& environment);

} // namespace fbide::script

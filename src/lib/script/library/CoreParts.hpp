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

// What `addCoreLibrary` consists of, apart from what is in its own file.

/// Functions for numbers, and random numbers.
void addMaths(Environment& environment);
/// Calculating with dates, and their constants.
void addDates(Environment& environment);
/// Functions for arrays and dictionaries.
void addCollections(Environment& environment);

} // namespace fbide::script

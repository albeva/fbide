//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"

namespace fbide::script {

/// Number at the start of a text, or 0, as `Val` reads it.
[[nodiscard]] auto readDouble(std::string_view text) -> double;

/// Integer at the start of a text, or 0. Ends at the limits of the type.
[[nodiscard]] auto readInteger(std::string_view text) -> std::int64_t;

/// Whether a text is `true` or starts with a number other than 0.
[[nodiscard]] auto readBoolean(std::string_view text) -> bool;

} // namespace fbide::script

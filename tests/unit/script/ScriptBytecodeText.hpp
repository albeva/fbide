//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Bytecode.hpp"

namespace fbide::script::test {

/// The instructions of a procedure, one a line.
[[nodiscard]] auto toText(const Bytecode& bytecode, const CompiledProcedure& procedure) -> std::string;

} // namespace fbide::script::test

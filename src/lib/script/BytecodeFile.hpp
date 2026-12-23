//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Bytecode.hpp"
#include "script/Environment.hpp"
#include "script/Script.hpp"

/**
 * Bytecode as bytes, for `Script::save` and `Script::load`.
 *
 * They start with everything that decides whether the bytecode is still right:
 * the version, the source and the environment. A checksum finds damaged bytes.
 * It is no protection against bytecode that was made to do harm, see `Script::load`.
 */
namespace fbide::script {

[[nodiscard]] auto saveBytecode(const Bytecode& bytecode, std::uint64_t sourceHash, const Environment& environment) -> std::string;

/// The bytecode refers to functions and variables of `environment`.
[[nodiscard]] auto loadBytecode(std::string_view bytes, std::uint64_t sourceHash, const Environment& environment) -> std::expected<Bytecode, LoadError>;

} // namespace fbide::script

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Value.hpp"

namespace fbide::script {

struct Parameter {
    std::string name;
    Type type = {};
    bool isByRef = false;
    std::optional<Value> defaultValue {};
    bool isAny = false; ///< Needs `Any` before the argument, see `Environment::function`.
};

/// What a call needs to know, for procedures of a script and of the host.
struct Signature {
    std::vector<Parameter> parameters {};
    Type result { .base = BaseType::None };
};

} // namespace fbide::script

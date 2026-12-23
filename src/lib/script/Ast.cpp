//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Ast.hpp"
using namespace fbide::script;

auto Expression::isVariable() const -> bool {
    if (const auto* element = as<ElementExpression>()) {
        return element->array->isVariable();
    }
    if (const auto* part = as<FieldExpression>()) {
        return part->record->isVariable();
    }
    return as<VariableExpression>() != nullptr;
}

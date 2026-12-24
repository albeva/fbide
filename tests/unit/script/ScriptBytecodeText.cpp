//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptBytecodeText.hpp"
#include "script/Operators.hpp"
using namespace fbide::script;

namespace {

/// Name of an opcode, and which operands it has.
struct Description {
    std::string_view name;
    bool hasA = false;
    bool hasB = false;
};

auto describeOpcode(const Opcode opcode) -> Description {
    switch (opcode) {
    case Opcode::PushConstant:
        return { .name = "PushConstant", .hasA = true };
    case Opcode::PushDefault:
        return { .name = "PushDefault", .hasA = true };
    case Opcode::Pop:
        return { .name = "Pop" };
    case Opcode::Swap:
        return { .name = "Swap" };
    case Opcode::LoadLocal:
        return { .name = "LoadLocal", .hasA = true };
    case Opcode::StoreLocal:
        return { .name = "StoreLocal", .hasA = true };
    case Opcode::LoadShared:
        return { .name = "LoadShared", .hasA = true };
    case Opcode::StoreShared:
        return { .name = "StoreShared", .hasA = true };
    case Opcode::ReferLocal:
        return { .name = "ReferLocal", .hasA = true };
    case Opcode::ReferShared:
        return { .name = "ReferShared", .hasA = true };
    case Opcode::ReferParameter:
        return { .name = "ReferParameter", .hasA = true };
    case Opcode::ReferElement:
        return { .name = "ReferElement" };
    case Opcode::ReferEntry:
        return { .name = "ReferEntry" };
    case Opcode::ReferField:
        return { .name = "ReferField", .hasA = true };
    case Opcode::CheckReference:
        return { .name = "CheckReference" };
    case Opcode::PeekReference:
        return { .name = "PeekReference", .hasA = true };
    case Opcode::LoadReference:
        return { .name = "LoadReference" };
    case Opcode::StoreReference:
        return { .name = "StoreReference" };
    case Opcode::AppendReference:
        return { .name = "AppendReference" };
    case Opcode::ReDimReference:
        return { .name = "ReDimReference", .hasA = true };
    case Opcode::EraseReference:
        return { .name = "EraseReference" };
    case Opcode::EraseEntry:
        return { .name = "EraseEntry" };
    case Opcode::SwapReferences:
        return { .name = "SwapReferences" };
    case Opcode::BoundOfReference:
        return { .name = "BoundOfReference", .hasA = true };
    case Opcode::MakeArray:
        return { .name = "MakeArray", .hasA = true, .hasB = true };
    case Opcode::SetItem:
        return { .name = "SetItem", .hasA = true };
    case Opcode::Unary:
        return { .name = "Unary", .hasA = true };
    case Opcode::Binary:
        return { .name = "Binary", .hasA = true };
    case Opcode::Convert:
        return { .name = "Convert", .hasA = true };
    case Opcode::Jump:
        return { .name = "Jump", .hasA = true };
    case Opcode::JumpIfTrue:
        return { .name = "JumpIfTrue", .hasA = true };
    case Opcode::JumpIfFalse:
        return { .name = "JumpIfFalse", .hasA = true };
    case Opcode::ForTest:
        return { .name = "ForTest", .hasB = true };
    case Opcode::ForStep:
        return { .name = "ForStep", .hasB = true };
    case Opcode::Call:
        return { .name = "Call", .hasA = true };
    case Opcode::Return:
        return { .name = "Return" };
    case Opcode::End:
        return { .name = "End" };
    case Opcode::Finish:
        return { .name = "Finish" };
    case Opcode::SetHandler:
        return { .name = "SetHandler", .hasA = true, .hasB = true };
    case Opcode::ClearHandler:
        return { .name = "ClearHandler", .hasB = true };
    case Opcode::CallHost:
        return { .name = "CallHost", .hasA = true, .hasB = true };
    case Opcode::LoadHost:
        return { .name = "LoadHost", .hasA = true };
    case Opcode::StoreHost:
        return { .name = "StoreHost", .hasA = true };
    case Opcode::PrintValue:
        return { .name = "PrintValue" };
    case Opcode::PrintColumn:
        return { .name = "PrintColumn" };
    case Opcode::PrintLine:
        return { .name = "PrintLine" };
    case Opcode::WriteValue:
        return { .name = "WriteValue" };
    case Opcode::WriteComma:
        return { .name = "WriteComma" };
    }
    return { .name = "?" };
}

/// What `a` stands for, where the number alone says little.
auto explain(const Bytecode& bytecode, const Instruction& instruction) -> std::string {
    switch (instruction.opcode) {
    case Opcode::PushConstant:
        return bytecode.constants[instruction.a].toText();
    case Opcode::PushDefault:
    case Opcode::MakeArray:
        return bytecode.types[instruction.a].name();
    case Opcode::Unary:
        return std::string { operatorText(static_cast<UnaryOperator>(instruction.a)) };
    case Opcode::Binary:
        return std::string { operatorText(static_cast<BinaryOperator>(instruction.a)) };
    case Opcode::Convert:
        return Type { .base = static_cast<BaseType>(instruction.a) }.name();
    case Opcode::Call:
        return bytecode.procedures[instruction.a].name;
    case Opcode::CallHost:
        return bytecode.functions[instruction.a]->name;
    case Opcode::LoadHost:
    case Opcode::StoreHost:
        return bytecode.variables[instruction.a]->name;
    default:
        return std::to_string(instruction.a);
    }
}

} // namespace

auto fbide::script::test::toText(const Bytecode& bytecode, const CompiledProcedure& procedure) -> std::string {
    std::string text;
    for (std::size_t index = 0; index < procedure.instructions.size(); index++) {
        const auto& instruction = procedure.instructions[index];
        const auto description = describeOpcode(instruction.opcode);
        text += std::to_string(index) + " " + std::string { description.name };
        if (description.hasA) {
            text += " " + explain(bytecode, instruction);
        }
        if (description.hasB) {
            text += " " + std::to_string(instruction.b);
        }
        text += "\n";
    }
    return text;
}

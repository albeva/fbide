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
    case Opcode::PushInteger:
        return { .name = "PushInteger", .hasA = true };
    case Opcode::PushDefault:
        return { .name = "PushDefault", .hasA = true };
    case Opcode::Pop:
        return { .name = "Pop" };
    case Opcode::Swap:
        return { .name = "Swap" };
    case Opcode::LoadLocal:
        return { .name = "LoadLocal", .hasA = true };
    case Opcode::TakeLocal:
        return { .name = "TakeLocal", .hasA = true };
    case Opcode::StoreLocal:
        return { .name = "StoreLocal", .hasA = true };
    case Opcode::LoadShared:
        return { .name = "LoadShared", .hasA = true };
    case Opcode::StoreShared:
        return { .name = "StoreShared", .hasA = true };
    case Opcode::LoadElement:
        return { .name = "LoadElement", .hasA = true, .hasB = true };
    case Opcode::StoreElement:
        return { .name = "StoreElement", .hasA = true, .hasB = true };
    case Opcode::PlaceLocal:
        return { .name = "PlaceLocal", .hasA = true, .hasB = true };
    case Opcode::PlaceShared:
        return { .name = "PlaceShared", .hasA = true, .hasB = true };
    case Opcode::PlaceParameter:
        return { .name = "PlaceParameter", .hasA = true, .hasB = true };
    case Opcode::PlaceElement:
        return { .name = "PlaceElement", .hasA = true, .hasB = true };
    case Opcode::PlaceEntry:
        return { .name = "PlaceEntry", .hasA = true, .hasB = true };
    case Opcode::PlaceField:
        return { .name = "PlaceField", .hasA = true, .hasB = true };
    case Opcode::PeekPlace:
        return { .name = "PeekPlace" };
    case Opcode::LoadPlace:
        return { .name = "LoadPlace", .hasA = true };
    case Opcode::StorePlace:
        return { .name = "StorePlace", .hasA = true };
    case Opcode::UpdatePlace:
        return { .name = "UpdatePlace", .hasA = true };
    case Opcode::AppendPlace:
        return { .name = "AppendPlace", .hasA = true };
    case Opcode::BoundOfPlace:
        return { .name = "BoundOfPlace", .hasA = true, .hasB = true };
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
        return { .name = "PeekReference" };
    case Opcode::ReDimReference:
        return { .name = "ReDimReference", .hasA = true };
    case Opcode::EraseReference:
        return { .name = "EraseReference" };
    case Opcode::EraseEntry:
        return { .name = "EraseEntry" };
    case Opcode::SwapReferences:
        return { .name = "SwapReferences" };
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
    case Opcode::AddInteger:
        return { .name = "AddInteger" };
    case Opcode::SubtractInteger:
        return { .name = "SubtractInteger" };
    case Opcode::MultiplyInteger:
        return { .name = "MultiplyInteger" };
    case Opcode::BinaryInteger:
        return { .name = "BinaryInteger", .hasA = true };
    case Opcode::BinaryDouble:
        return { .name = "BinaryDouble", .hasA = true };
    case Opcode::CompareInteger:
        return { .name = "CompareInteger", .hasA = true };
    case Opcode::CompareDouble:
        return { .name = "CompareDouble", .hasA = true };
    case Opcode::IntegerToBoolean:
        return { .name = "IntegerToBoolean" };
    case Opcode::IntegerToDouble:
        return { .name = "IntegerToDouble" };
    case Opcode::Jump:
        return { .name = "Jump", .hasA = true };
    case Opcode::JumpIfTrue:
        return { .name = "JumpIfTrue", .hasA = true };
    case Opcode::JumpIfFalse:
        return { .name = "JumpIfFalse", .hasA = true };
    case Opcode::JumpIfInteger:
        return { .name = "JumpIfInteger", .hasA = true, .hasB = true };
    case Opcode::JumpIfDouble:
        return { .name = "JumpIfDouble", .hasA = true, .hasB = true };
    case Opcode::JumpUnlessDouble:
        return { .name = "JumpUnlessDouble", .hasA = true, .hasB = true };
    case Opcode::ForTest:
        return { .name = "ForTest", .hasB = true };
    case Opcode::ForStep:
        return { .name = "ForStep", .hasB = true };
    case Opcode::ForNext:
        return { .name = "ForNext", .hasA = true, .hasB = true };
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
    case Opcode::BinaryInteger:
    case Opcode::BinaryDouble:
    case Opcode::CompareInteger:
    case Opcode::CompareDouble:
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

/// The same for `b`.
auto explainOther(const Instruction& instruction) -> std::string {
    switch (instruction.opcode) {
    case Opcode::JumpIfInteger:
    case Opcode::JumpIfDouble:
    case Opcode::JumpUnlessDouble:
        return std::string { operatorText(static_cast<BinaryOperator>(instruction.b)) };
    case Opcode::ForNext: {
        const auto slots = ForSlots::from(instruction.b);
        return std::to_string(slots.counter) + " " + std::to_string(slots.limit);
    }
    default:
        return std::to_string(instruction.b);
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
            text += " " + explainOther(instruction);
        }
        text += "\n";
    }
    return text;
}

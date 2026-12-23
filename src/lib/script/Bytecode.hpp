//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/HostTypes.hpp"

/**
 * What `Machine` executes.
 *
 * A procedure is a list of instructions that work on two stacks. The stack of
 * values has the variables of the active procedures and intermediate results.
 * The stack of references has places that can be read and written: a variable,
 * or a part of one such as `list(3).name`. A parameter `ByRef` is a reference.
 *
 * `Generator` makes only valid code from a program without errors. So `Machine`
 * doesn't check operands and types again.
 */
namespace fbide::script {

/// The comments show the operands `a` and `b`, and what the instruction takes
/// from the stack of values and puts there.
enum class Opcode : std::uint8_t {
    // Values
    PushConstant, ///< a: constant. () -> value
    PushDefault,  ///< a: type. () -> value
    Pop,          ///< value -> ()
    Swap,         ///< x, y -> y, x

    // Variables of the current procedure and of the main program
    LoadLocal,   ///< a: slot. () -> value
    StoreLocal,  ///< a: slot. value -> ()
    LoadShared,  ///< a: slot. () -> value
    StoreShared, ///< a: slot. value -> ()

    // Making references
    ReferLocal,     ///< a: slot
    ReferShared,    ///< a: slot
    ReferParameter, ///< a: parameter, counting only those by reference
    ReferElement,   ///< The last reference becomes one to its element. index -> ()
    ReferField,     ///< a: field. The last reference becomes one to its field.
    CheckReference, ///< Error when the last reference has an index outside the bounds.

    // Using the last reference. All but the first remove it.
    PeekReference,    ///< () -> value
    LoadReference,    ///< () -> value
    StoreReference,   ///< value -> ()
    AppendReference,  ///< text -> ()
    ReDimReference,   ///< a: 1 to keep the values. lower, upper -> ()
    EraseReference,   ///< () -> ()
    BoundOfReference, ///< a: 1 for the upper. () -> Integer

    // Arrays and records as values
    MakeArray,    ///< a: type of an element, b: number of values that will follow. lower, upper -> array
    SetItem,      ///< a: number of the item from 0. array, value -> array
    ItemOfValue,  ///< array, index -> value
    FieldOfValue, ///< a: field. record -> value
    BoundOfValue, ///< a: 1 for the upper. array -> Integer

    // Operators
    Unary,   ///< a: `UnaryOperator`. x -> value
    Binary,  ///< a: `BinaryOperator`. x, y -> value
    Convert, ///< a: `BaseType`. x -> value

    // Control flow. Jumps have the target in `a`.
    Jump,
    JumpIfTrue,  ///< Boolean -> ()
    JumpIfFalse, ///< Boolean -> ()
    ForTest,     ///< b: slot of the limit, followed by the step. counter -> Boolean, whether there is a round
    ForStep,     ///< b: as above. counter -> Boolean, whether there is another round, next counter
    Call,        ///< a: procedure. Takes values and references of the arguments. arguments -> result of a function
    Return,
    End, ///< Integer -> ()

    // Host
    CallHost,  ///< a: function, b: 1 to ignore the result. arguments -> result, if not ignored
    LoadHost,  ///< a: variable. () -> value
    StoreHost, ///< a: variable. value -> ()

    // Output
    PrintValue,  ///< value -> ()
    PrintColumn, ///< To the next column.
    PrintLine,
    WriteValue, ///< value -> ()
    WriteComma,
};

struct Instruction {
    Opcode opcode;
    std::uint32_t a = 0;
    std::uint32_t b = 0;
};

/// Slots of a procedure: parameters by value, the result of a function, then
/// the other variables.
struct CompiledProcedure {
    std::string name; ///< Empty for the main program.
    std::vector<Instruction> instructions;
    std::vector<Position> positions; ///< For each instruction, for errors.
    std::size_t values = 0;          ///< Number of parameters by value.
    std::size_t references = 0;      ///< Number of parameters by reference.
    std::size_t slots = 0;
    bool isFunction = false;
};

/// A whole script. Doesn't need the tree any more.
struct Bytecode {
    std::vector<CompiledProcedure> procedures; ///< The main program is the first.
    std::vector<Value> constants;
    std::vector<Type> types;
    std::vector<const HostFunction*> functions; ///< Belong to the environment.
    std::vector<const HostVariable*> variables;
    std::vector<std::unique_ptr<RecordType>> recordTypes; ///< What `types` refers to.
};

/// Readable form of a procedure for tests and debugging, one instruction a line.
[[nodiscard]] auto toText(const Bytecode& bytecode, const CompiledProcedure& procedure) -> std::string;

} // namespace fbide::script

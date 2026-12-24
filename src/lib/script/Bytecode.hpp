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
 * A procedure is a list of instructions that work on a stack of values. It has
 * the variables of the active procedures and intermediate results. All types
 * are known before, so what is most common has instructions for one type.
 *
 * There are two ways to a part of a variable, such as `list(3).name`. For what
 * a single statement does, the indexes are put on the stack, and then a few
 * instructions go to the place itself. A reference is kept for longer: it has
 * the steps to a part, and follows them again at each use. A parameter `ByRef`
 * is one, and they have a stack of their own.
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
    PushInteger,  ///< a: the value, when 32 bits are enough. () -> Integer
    PushDefault,  ///< a: type. () -> value
    Pop,          ///< value -> ()
    Swap,         ///< x, y -> y, x

    // Variables of the current procedure and of the main program
    LoadLocal,    ///< a: slot. () -> value
    TakeLocal,    ///< The same for a variable that ends now. Moves its value, so nobody shares it. () -> value
    StoreLocal,   ///< a: slot. value -> ()
    LoadShared,   ///< a: slot. () -> value
    StoreShared,  ///< a: slot. value -> ()
    LoadElement,  ///< a: slot of an array, b: 1 for one of the main program. index -> value
    StoreElement, ///< a, b: as above. value, index -> ()

    // Going to a place. b: 1 to change it, which creates missing entries of dictionaries.
    PlaceLocal,     ///< a: slot
    PlaceShared,    ///< a: slot
    PlaceParameter, ///< a: parameter, counting only those by reference
    PlaceElement,   ///< a: how far its index is below the last value
    PlaceEntry,     ///< a: how far its key is below the last value
    PlaceField,     ///< a: field

    // Using the place. a: number of indexes, which all but the first remove
    PeekPlace,    ///< () -> value. For a place to change.
    LoadPlace,    ///< indexes -> value
    StorePlace,   ///< value, indexes -> ()
    UpdatePlace,  ///< indexes, value -> ()
    AppendPlace,  ///< indexes, text -> ()
    BoundOfPlace, ///< b: 1 for the upper. indexes -> Integer

    // Making references
    ReferLocal,     ///< a: slot
    ReferShared,    ///< a: slot
    ReferParameter, ///< a: parameter, counting only those by reference
    ReferElement,   ///< The last reference becomes one to its element. index -> ()
    ReferEntry,     ///< The same for an entry of a dictionary. key -> ()
    ReferField,     ///< a: field. The last reference becomes one to its field.
    CheckReference, ///< Error when the last reference has an index outside the bounds, or a key that isn't there.

    // Using the last reference. All but the first remove it.
    PeekReference,  ///< Creates missing entries of dictionaries. () -> value
    ReDimReference, ///< a: 1 to keep the values. lower, upper -> ()
    EraseReference, ///< () -> ()
    EraseEntry,     ///< key -> ()
    SwapReferences, ///< Removes the last two. () -> ()

    // Arrays with their first values
    MakeArray, ///< a: type of an element, b: number of values that will follow. lower, upper -> array
    SetItem,   ///< a: number of the item from 0. array, value -> array

    // Operators
    Unary,            ///< a: `UnaryOperator`. x -> value
    Binary,           ///< a: `BinaryOperator`. Two texts or Booleans -> value
    Convert,          ///< a: `BaseType`. x -> value
    AddInteger,       ///< x, y -> Integer
    SubtractInteger,  ///< x, y -> Integer
    MultiplyInteger,  ///< x, y -> Integer
    BinaryInteger,    ///< a: any other `BinaryOperator` that isn't a comparison. x, y -> Integer
    BinaryDouble,     ///< a: the same for all. x, y -> Double
    CompareInteger,   ///< a: `BinaryOperator`. x, y -> Integer
    CompareDouble,    ///< a: `BinaryOperator`. x, y -> Integer
    IntegerToBoolean, ///< x -> Boolean
    IntegerToDouble,  ///< x -> Double

    // Control flow. Jumps have the target in `a`.
    Jump,
    JumpIfTrue,       ///< Boolean -> ()
    JumpIfFalse,      ///< Boolean -> ()
    JumpIfInteger,    ///< b: comparison. x, y -> ()
    JumpIfDouble,     ///< b: comparison. x, y -> ()
    JumpUnlessDouble, ///< b: comparison. Not the opposite one, as that is false too for `nan`. x, y -> ()
    ForTest,          ///< b: slot of the limit, followed by the step. counter -> Boolean, whether there is a round
    ForStep,          ///< b: as above. counter -> Boolean, whether there is another round, next counter
    ForNext,          ///< Both and the jump for a local Integer. a: start of the body, b: as above, and the slot of the counter from bit 16 on
    Call,             ///< a: procedure. Takes values and references of the arguments. arguments -> result of a function
    Return,
    End,          ///< Ends the script. Integer -> ()
    Finish,       ///< Ends the main program, or a call from the host.
    SetHandler,   ///< a: where errors go, b: 1 for `Local`
    ClearHandler, ///< b: 1 for `Local`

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

/// The operand `b` of `Opcode::ForNext`: two slots of 16 bits.
struct ForSlots {
    static constexpr std::size_t kMost = 0xFFFF;
    std::size_t counter = 0;
    std::size_t limit = 0;

    [[nodiscard]] static constexpr auto from(const std::uint32_t operand) -> ForSlots { return { .counter = operand >> 16U, .limit = operand & kMost }; }
    [[nodiscard]] constexpr auto operand() const -> std::size_t { return (counter << 16U) | limit; }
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
    std::size_t depth = 0; ///< At least as many as the values of a statement on top of the slots.
    bool isFunction = false;
};

/// A procedure of the script that the host can call.
struct EntryPoint {
    std::string name; ///< In lower case, as `Environment::findProcedure` knows it.
    std::size_t procedure = 0;
    std::vector<bool> isByRef {}; ///< For each parameter.
};

/// A whole script. Doesn't need the tree any more.
struct Bytecode {
    std::vector<CompiledProcedure> procedures; ///< The main program is the first.
    std::vector<EntryPoint> entryPoints;
    std::vector<Value> constants;
    std::vector<Type> types;
    std::vector<const HostFunction*> functions; ///< Belong to the environment.
    std::vector<const HostVariable*> variables;
    std::vector<std::unique_ptr<RecordType>> recordTypes; ///< What `types` refers to.
};

} // namespace fbide::script

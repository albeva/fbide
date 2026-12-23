//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptBytecodeText.hpp"
#include "ScriptTestSupport.hpp"
#include "script/Checker.hpp"
#include "script/Generator.hpp"
#include "script/Lexer.hpp"
#include "script/Parser.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Bytecode of a script without errors.
auto generate(const std::string_view source, const Environment& environment) -> Bytecode {
    std::vector<Diagnostic> diagnostics;
    auto program = Parser { Lexer { source, diagnostics }.tokenize(), diagnostics }.parse();
    Checker { program, environment, diagnostics }.check();
    EXPECT_EQ(describeErrors(diagnostics), "");
    return diagnostics.empty() ? Generator { program }.generate() : Bytecode {};
}

/// Instructions of the main program, and of each procedure after its name.
auto listing(const std::string_view source) -> std::string {
    const auto environment = makeEnvironment();
    const auto bytecode = generate(source, *environment);
    std::string text;
    for (const auto& procedure : bytecode.procedures) {
        text += (procedure.name.empty() ? "" : procedure.name + ":\n") + toText(bytecode, procedure);
    }
    return text;
}

} // namespace

TEST(ScriptBytecodeTests, Expressions) {
    EXPECT_EQ(listing("Dim n As Integer, d As Double\nd = n + 1.5"), "0 PushDefault Integer\n1 StoreLocal 0\n2 PushDefault Double\n3 StoreLocal 1\n"
                                                                     "4 LoadLocal 0\n5 Convert Double\n6 PushConstant 1.5\n7 Binary +\n8 StoreLocal 1\n"
                                                                     "9 PushConstant 0\n10 End\n");
}

TEST(ScriptBytecodeTests, ConstantsAreCalculatedBefore) {
    EXPECT_EQ(listing("Const k = 6\nPrint k * 7 + 0"), "0 PushConstant 42\n1 PrintValue\n2 PrintLine\n3 PushConstant 0\n4 End\n");
}

TEST(ScriptBytecodeTests, Jumps) {
    EXPECT_EQ(listing("Dim n As Integer\nWhile n < 3 AndAlso n <> 1\nn += 1\nWend"), "0 PushDefault Integer\n1 StoreLocal 0\n"
                                                                                     "2 LoadLocal 0\n3 PushConstant 3\n4 Binary <\n5 Convert Boolean\n6 JumpIfFalse 12\n"
                                                                                     "7 LoadLocal 0\n8 PushConstant 1\n9 Binary <>\n10 Convert Boolean\n11 Jump 13\n"
                                                                                     "12 PushConstant false\n13 JumpIfFalse 20\n"
                                                                                     "14 PushConstant 1\n15 LoadLocal 0\n16 Swap\n17 Binary +\n18 StoreLocal 0\n19 Jump 2\n"
                                                                                     "20 PushConstant 0\n21 End\n");
}

TEST(ScriptBytecodeTests, References) {
    EXPECT_EQ(listing("Type T\nx(3) As Integer\nEnd Type\nDim v As T\nChange v.x(1), 5\nSub Change(ByRef a As Integer, b As Integer)\na = b\nEnd Sub"),
        "0 PushDefault T\n1 StoreLocal 0\n2 ReferLocal 0\n3 ReferField 0\n4 PushConstant 1\n5 ReferElement\n6 CheckReference\n7 PushConstant 5\n8 Call Change\n9 PushConstant 0\n10 End\n"
        "Change:\n0 LoadLocal 0\n1 ReferParameter 0\n2 StoreReference\n3 Return\n");
}

TEST(ScriptBytecodeTests, HostNamesAreListedOnce) {
    const auto text = listing("Print Len(\"a\"); Len(\"b\")\nKill \"x\"\nIf Kill(\"x\") Then End");
    EXPECT_TRUE(text.contains("CallHost Len 0")) << text;
    EXPECT_TRUE(text.contains("CallHost Kill 1")) << text;
    EXPECT_TRUE(text.contains("CallHost Kill 0")) << text;
}

TEST(ScriptBytecodeTests, ConstantsAreListedOnce) {
    const auto environment = makeEnvironment();
    const auto bytecode = generate("Dim d As Double\nPrint 1; 1; 2; \"1\"; \"1\"; 1.0; 1.0; True; 1\nd = 0.0\nd = -0.0\nd = 0.0", *environment);
    std::string text;
    for (const auto& constant : bytecode.constants) {
        text += constant.type().name() + " " + constant.toText() + "\n";
    }
    // The last one is the exit code.
    EXPECT_EQ(text, "Integer 1\nInteger 2\nString 1\nDouble 1\nBoolean true\nDouble 0\nDouble -0\nInteger 0\n");
}

/// Statements leave nothing on the stacks. `Machine` asserts it, so this needs
/// one of each kind.
TEST(ScriptBytecodeTests, StatementsLeaveNothingOnTheStack) {
    constexpr std::string_view source = "Type T\ns As String\nlist(3) As Integer\nEnd Type\n"
                                        "Function F(s As String, ByRef n As Integer, a() As Integer) As Integer\nReturn n + a(0)\nEnd Function\n"
                                        "For i As Integer = 1 To 3\n"
                                        "Dim v As T, w As T = v, x(1) As Integer = {i, 2}\n"
                                        "v.list(1) += F(v.s, v.list(2), v.list())\n"
                                        "F(\"a\", 5, x()) : Len(\"x\")\n"
                                        "v.s &= \"x\" : ReDim Preserve v.list(5) : Erase x\n"
                                        "Select Case v.s\nCase \"a\", \"b\" To \"c\"\nPrint 1\nCase Is > \"c\"\nIf i = 2 Then Exit Select\nEnd Select\n"
                                        "For k As Integer = 0 To UBound(v.list)\nIf v.list(k) Then Continue For\nIf i = 3 Then Exit For\nNext\nIf Open(\"no/file.txt\" For Input As #i) Then Close : Reset\n"
                                        "Print UBound(v.list); IIf(i, 1, 2); Probe\nNext";
    const auto environment = makeEnvironment([&](Environment& target) {
        target.function("Probe", {}, [] { return true; });
    });
    EXPECT_EQ(run(source, environment), " 5 1true\n 5 1true\n 5 1true\n");
}

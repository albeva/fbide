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
                                                                     "4 LoadLocal 0\n5 IntegerToDouble\n6 PushConstant 1.5\n7 BinaryDouble +\n8 StoreLocal 1\n"
                                                                     "9 Finish\n");
    EXPECT_EQ(listing("Dim s As String = \"a\", n As Integer\ns &= s & 1\nn = (s < \"b\") + n * 2"), "0 PushConstant a\n1 StoreLocal 0\n2 PushDefault Integer\n3 StoreLocal 1\n"
                                                                                                     "4 LoadLocal 0\n5 PushConstant 1\n6 Binary &\n7 PlaceLocal 0 1\n8 AppendPlace 0\n"
                                                                                                     "9 LoadLocal 0\n10 PushConstant b\n11 Binary <\n12 LoadLocal 1\n13 PushInteger 2\n14 MultiplyInteger\n15 AddInteger\n16 StoreLocal 1\n"
                                                                                                     "17 Finish\n");
}

TEST(ScriptBytecodeTests, ConstantsAreCalculatedBefore) {
    EXPECT_EQ(listing("Const k = 6\nPrint k * 7 + 0"), "0 PushInteger 42\n1 PrintValue\n2 PrintLine\n3 Finish\n");
    EXPECT_EQ(listing("Const k = -1\nPrint k; 2147483648"), "0 PushInteger 4294967295\n1 PrintValue\n2 PushConstant 2147483648\n3 PrintValue\n4 PrintLine\n5 Finish\n");
}

TEST(ScriptBytecodeTests, Jumps) {
    // Both conditions jump away on their own.
    EXPECT_EQ(listing("Dim n As Integer\nWhile n < 3 AndAlso n <> 1\nn += 1\nWend"), "0 PushDefault Integer\n1 StoreLocal 0\n"
                                                                                     "2 LoadLocal 0\n3 PushInteger 3\n4 JumpIfInteger 13 >=\n"
                                                                                     "5 LoadLocal 0\n6 PushInteger 1\n7 JumpIfInteger 13 =\n"
                                                                                     "8 LoadLocal 0\n9 PushInteger 1\n10 AddInteger\n11 StoreLocal 0\n12 Jump 2\n"
                                                                                     "13 Finish\n");
    // With `nan`, "not less" isn't the same as "greater or equal".
    EXPECT_EQ(listing("Dim d As Double\nIf d < 1 Then Print\nDo : Loop Until d < 1"), "0 PushDefault Double\n1 StoreLocal 0\n"
                                                                                      "2 LoadLocal 0\n3 PushConstant 1\n4 JumpUnlessDouble 6 <\n5 PrintLine\n"
                                                                                      "6 LoadLocal 0\n7 PushConstant 1\n8 JumpUnlessDouble 6 <\n"
                                                                                      "9 Finish\n");
}

TEST(ScriptBytecodeTests, Loops) {
    EXPECT_EQ(listing("Dim n As Integer\nFor i As Integer = 1 To 9\nn += i\nNext"), "0 PushDefault Integer\n1 StoreLocal 0\n"
                                                                                    "2 PushInteger 1\n3 StoreLocal 1\n4 PushInteger 9\n5 StoreLocal 2\n6 PushInteger 1\n7 StoreLocal 3\n"
                                                                                    "8 LoadLocal 1\n9 ForTest 2\n10 JumpIfFalse 16\n"
                                                                                    "11 LoadLocal 0\n12 LoadLocal 1\n13 AddInteger\n14 StoreLocal 0\n15 ForNext 11 1 2\n"
                                                                                    "16 Finish\n");
}

TEST(ScriptBytecodeTests, References) {
    EXPECT_EQ(listing("Type T\nx(3) As Integer\nEnd Type\nDim v As T\nChange v.x(1), 5\nSub Change(ByRef a As Integer, b As Integer)\na = b\nEnd Sub"),
        "0 PushDefault T\n1 StoreLocal 0\n2 ReferLocal 0\n3 ReferField 0\n4 PushInteger 1\n5 ReferElement\n6 CheckReference\n7 PushInteger 5\n8 Call Change\n9 Finish\n"
        "Change:\n0 LoadLocal 0\n1 PlaceParameter 0 1\n2 StorePlace 0\n3 Return\n");
}

TEST(ScriptBytecodeTests, PartsOfVariables) {
    const std::string variables = "Type T\nx(3) As Integer\ns As String\nEnd Type\nDim v(2) As T, a(2) As Integer, d(String) As T\n";
    const auto code = [&](const std::string& statement) {
        const auto all = listing(variables + statement);
        const auto before = listing(variables);
        const auto start = before.rfind('\n', before.size() - 2) + 1;
        return all.substr(start, all.rfind('\n', all.size() - 2) + 1 - start);
    };
    const auto first = code("Print").substr(0, code("Print").find(' ')); // Number of the first instruction.
    EXPECT_TRUE(code("a(1) = a(2)").starts_with(first + " PushInteger 2\n")) << code("a(1) = a(2)");
    EXPECT_TRUE(code("a(1) = a(2)").contains(" LoadElement 1 0\n")) << code("a(1) = a(2)");
    EXPECT_TRUE(code("a(1) = a(2)").contains(" StoreElement 1 0\n"));
    // The indexes once, then the way for each use.
    const auto change = code("v(1).x(2) *= 3");
    EXPECT_TRUE(change.contains(" PlaceLocal 0 1\n")) << change;
    EXPECT_TRUE(change.contains(" PlaceElement 2 1\n")) << change;
    EXPECT_TRUE(change.contains(" PlaceField 0 1\n")) << change;
    EXPECT_TRUE(change.contains(" PlaceElement 1 1\n")) << change;
    EXPECT_TRUE(change.contains(" UpdatePlace 2\n")) << change;
    EXPECT_FALSE(change.contains("Refer")) << change;
    EXPECT_TRUE(code("Print UBound(v(0).x)").contains(" BoundOfPlace 1 1\n"));
    EXPECT_TRUE(code("Print d(\"k\").s").contains(" PlaceEntry 0 0\n"));
    EXPECT_TRUE(code("d(\"k\").s &= \"x\"").contains(" AppendPlace 1\n"));
}

TEST(ScriptBytecodeTests, HostNamesAreListedOnce) {
    const auto text = listing("Print Len(\"a\"); Len(\"b\")\nKill \"x\"\nIf Kill(\"x\") Then End");
    EXPECT_TRUE(text.contains("CallHost Len 0")) << text;
    EXPECT_TRUE(text.contains("CallHost Kill 1")) << text;
    EXPECT_TRUE(text.contains("CallHost Kill 0")) << text;
}

TEST(ScriptBytecodeTests, ConstantsAreListedOnce) {
    const auto environment = makeEnvironment();
    const auto bytecode = generate("Dim d As Double\nPrint 5000000000; 5000000000; 2; \"1\"; \"1\"; 1.0; 1.0; True; 1\nd = 0.0\nd = -0.0\nd = 0.0", *environment);
    std::string text;
    for (const auto& constant : bytecode.constants) {
        text += constant.type().name() + " " + constant.toText() + "\n";
    }
    EXPECT_EQ(text, "Integer 5000000000\nString 1\nDouble 1\nBoolean true\nDouble 0\nDouble -0\n");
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

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "script/Lexer.hpp"
#include "script/Parser.hpp"

using namespace fbide;
using namespace fbide::script;

namespace {

struct Parsed {
    Program program;
    std::vector<Diagnostic> errors;
};

auto parse(const std::string_view source) -> Parsed {
    Parsed result;
    auto tokens = Lexer { source, result.errors }.tokenize();
    result.program = Parser { std::move(tokens), result.errors }.parse();
    return result;
}

auto show(const ExpressionPtr& expression) -> std::string;

auto showArguments(const std::optional<std::vector<ExpressionPtr>>& arguments) -> std::string {
    if (!arguments) {
        return {};
    }
    std::string text = "(";
    for (const auto& argument : *arguments) {
        text += (text.size() > 1 ? "," : "") + show(argument);
    }
    return text + ")";
}

/// The expression with parentheses around each operator.
auto show(const ExpressionPtr& expression) -> std::string {
    if (expression == nullptr) {
        return "?";
    }
    return std::visit(
        Visitor {
            [](const LiteralExpression& node) { return node.value.is<std::string>() ? "\"" + node.value.toText() + "\"" : node.value.toText(); },
            [](const NameExpression& node) { return node.name + showArguments(node.arguments); },
            [](const MemberExpression& node) { return show(node.base) + "." + node.name + showArguments(node.arguments); },
            [](const UnaryExpression& node) { return "(" + std::string { operatorText(node.op) } + " " + show(node.operand) + ")"; },
            [](const BinaryExpression& node) { return "(" + show(node.left) + " " + std::string { operatorText(node.op) } + " " + show(node.right) + ")"; },
            [](const IIfExpression& node) { return "IIf(" + show(node.condition) + "," + show(node.whenTrue) + "," + show(node.whenFalse) + ")"; },
            [](const BoundExpression& node) { return (node.isUpper ? "UBound(" : "LBound(") + show(node.array) + ")"; },
            [](const auto&) { return std::string { "made by the checker" }; },
        },
        expression->node
    );
}

/// The only expression of `Print <source>`.
auto expression(const std::string_view source) -> std::string {
    const auto result = parse("Print " + std::string { source });
    if (!result.errors.empty()) {
        return result.errors[0].message;
    }
    return show(std::get<PrintStatement>(result.program.main.body.at(0)->node).items.at(0).value);
}

/// The first statement of a script without errors.
template<typename T>
auto first(const Parsed& parsed) -> const T& {
    EXPECT_TRUE(parsed.errors.empty()) << parsed.errors.at(0).message;
    return std::get<T>(parsed.program.main.body.at(0)->node);
}

/// What the only statement of a script calls. Several calls for a file start
/// with its number.
auto calls(const std::string_view source) -> std::string {
    const auto result = parse(source);
    if (!result.errors.empty()) {
        return result.errors[0].message;
    }
    const auto& node = result.program.main.body.at(0)->node;
    if (const auto* call = std::get_if<CallStatement>(&node)) {
        return show(call->call);
    }
    const auto& statement = std::get<FileStatement>(node);
    std::string text = statement.number == nullptr ? "" : show(statement.number) + ": ";
    for (const auto& call : statement.calls) {
        text += show(call) + " ";
    }
    return text;
}

/// All errors as "line: message".
auto errors(const std::string_view source) -> std::string {
    std::string text;
    for (const auto& error : parse(source).errors) {
        text += std::to_string(error.position.line) + ": " + error.message + "\n";
    }
    return text;
}

} // namespace

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

TEST(ScriptParserTests, NeighbouringLevelsOfOperators) {
    // Looser operator first. Each has to keep the tighter one together, on both sides.
    constexpr std::array levels { "AndAlso", "Xor", "Or", "And", "=", "&", "+", "Shl", "Mod", "\\", "*", "^" };
    for (std::size_t index = 0; index + 1 < levels.size(); index++) {
        const std::string loose = levels[index];
        const std::string tight = levels[index + 1];
        EXPECT_EQ(expression("a " + loose + " b " + tight + " c"), "(a " + loose + " (b " + tight + " c))");
        EXPECT_EQ(expression("a " + tight + " b " + loose + " c"), "((a " + tight + " b) " + loose + " c)");
    }
}

TEST(ScriptParserTests, OperatorsOfOneLevelGroupFromTheLeft) {
    EXPECT_EQ(expression("a - b - c"), "((a - b) - c)");
    EXPECT_EQ(expression("2^3^2"), "((2 ^ 3) ^ 2)");
    EXPECT_EQ(expression("a / b * c"), "((a / b) * c)");
    EXPECT_EQ(expression("a = b <> c"), "((a = b) <> c)");
    EXPECT_EQ(expression("a Xor b Eqv c Imp d"), "(((a Xor b) Eqv c) Imp d)");
    EXPECT_EQ(expression("1 OrElse 0 AndAlso 0"), "((1 OrElse 0) AndAlso 0)");
}

TEST(ScriptParserTests, PrefixOperators) {
    EXPECT_EQ(expression("-2^2"), "(- (2 ^ 2))");
    EXPECT_EQ(expression("2^-1"), "(2 ^ (- 1))");
    EXPECT_EQ(expression("2^-1^2"), "(2 ^ (- (1 ^ 2)))");
    EXPECT_EQ(expression("- -5"), "(- (- 5))");
    EXPECT_EQ(expression("-5 Mod 3"), "((- 5) Mod 3)");
    EXPECT_EQ(expression("2 * -3"), "(2 * (- 3))");
    EXPECT_EQ(expression("Not a = b"), "(Not (a = b))");
    EXPECT_EQ(expression("Not a And b"), "((Not a) And b)");
    EXPECT_EQ(expression("2 * Not 1 + 1"), "(2 * (Not (1 + 1)))");
}

TEST(ScriptParserTests, References) {
    EXPECT_EQ(expression("a"), "a");
    EXPECT_EQ(expression("a()"), "a()");
    EXPECT_EQ(expression("a(1, b(2))"), "a(1,b(2))");
    EXPECT_EQ(expression("a.b(1).c.d(2, 3)"), "a.b(1).c.d(2,3)");
    EXPECT_EQ(expression("a.type"), "a.type");
    EXPECT_EQ(expression("String(3, \"-\")"), "String(3,\"-\")");
    EXPECT_EQ(expression("IIf(a, 1, 2) + UBound(b)"), "(IIf(a,1,2) + UBound(b))");
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

TEST(ScriptParserTests, Dim) {
    const auto parsed = parse("Dim Shared a As Integer = 1, b(3) As String, c(1 To 2) As Double = {1, 2}, d() As Asset, e(...) As Integer = {1}, f(Any) As String");
    const auto& variables = first<DimStatement>(parsed).variables;
    EXPECT_TRUE(first<DimStatement>(parsed).isShared);
    ASSERT_EQ(variables.size(), 6U);
    EXPECT_EQ(show(variables[0].value), "1");
    EXPECT_FALSE(variables[0].bounds);
    EXPECT_EQ(show(variables[1].bounds->upper), "3");
    EXPECT_EQ(show(variables[2].bounds->lower), "1");
    EXPECT_EQ(variables[2].list->size(), 2U);
    EXPECT_EQ(variables[3].bounds->upper, nullptr);
    EXPECT_EQ(variables[3].typeName->record, "Asset");
    EXPECT_TRUE(variables[4].bounds->fromList);
    EXPECT_EQ(variables[5].bounds->upper, nullptr);
}

/// Only the word means a dynamic array, and not a text with the same letters.
TEST(ScriptParserTests, BoundsFromATextAreNotAny) {
    const auto parsed = parse("Dim a(\"any\") As Integer");
    EXPECT_EQ(show(first<DimStatement>(parsed).variables[0].bounds->upper), "\"any\"");
}

TEST(ScriptParserTests, DimWithTheTypeFirst) {
    const auto parsed = parse("Dim As Integer a, b(2) = {1, 2, 3}, c = 5");
    const auto& variables = first<DimStatement>(parsed).variables;
    ASSERT_EQ(variables.size(), 3U);
    for (const auto& variable : variables) {
        EXPECT_EQ(variable.typeName->base, BaseType::Integer);
    }
}

TEST(ScriptParserTests, VarAndConst) {
    EXPECT_EQ(first<DimStatement>(parse("Var a = 1, b = \"x\"")).variables.size(), 2U);
    const auto parsed = parse("Const a = 1, b As String = \"k\"");
    const auto& constants = first<ConstStatement>(parsed).constants;
    EXPECT_FALSE(constants[0].typeName);
    EXPECT_EQ(constants[1].typeName->base, BaseType::String);
    EXPECT_EQ(first<ConstStatement>(parse("Const As Integer c = 4")).constants[0].typeName->base, BaseType::Integer);
}

TEST(ScriptParserTests, TypeWithEveryFormOfField) {
    const auto parsed = parse(R"(Type Asset
    source As String
    As Integer x, y
    Dim z As Double, w As Boolean

    tags(Any) As String ' dynamic
    sizes(1 To 3) As Integer : inner(2) As Other
    name As String
    type As Integer
    end As Integer
End Type)");
    const auto& type = first<TypeStatement>(parsed);
    EXPECT_EQ(type.name, "Asset");
    std::string names;
    for (const auto& field : type.fields) {
        names += field.name + (field.bounds ? "() " : " ");
    }
    EXPECT_EQ(names, "source x y z w tags() sizes() inner() name type end ");
}

TEST(ScriptParserTests, TypeOnOneLine) {
    EXPECT_EQ(first<TypeStatement>(parse("Type A : x As Integer : y As String : End Type")).fields.size(), 2U);
}

TEST(ScriptParserTests, TypeRefusesWhatIsNotAField) {
    EXPECT_EQ(errors("Type A\nDeclare Sub B()\nn As Integer = 5\nConst c = 1\nEnd Type\nPrint 1"),
        "2: A Type has only fields, not 'Declare'\n"
        "3: Fields can't have a default value\n"
        "4: A Type has only fields, not 'Const'\n");
    EXPECT_EQ(errors("Type A Extends B\nn As Integer\nEnd Type"), "1: Scripts don't support 'Extends': a Type can't be derived from another one\n");
    EXPECT_EQ(errors("Type A As Integer\nPrint 1"), "1: Scripts have no other names for types\n");
    EXPECT_EQ(errors("If 1 Then\nType A\nn As Integer\nEnd Type\nEnd If"), "2: A Type has to be outside of procedures and blocks\n");
}

TEST(ScriptParserTests, Namespaces) {
    const auto parsed = parse("Namespace A.B\nDim x As Integer\nNamespace C : Sub S() : End Sub : End Namespace\nEnd Namespace");
    const auto& outer = first<NamespaceStatement>(parsed);
    EXPECT_EQ(outer.path, "A.B");
    ASSERT_EQ(outer.body.size(), 2);
    EXPECT_EQ(std::get<NamespaceStatement>(outer.body[1]->node).path, "C");
    EXPECT_EQ(errors("Namespace A\nDim x As Integer"), "2: Missing 'End Namespace' for the 'Namespace' in line 1\n");
    EXPECT_EQ(errors("End Namespace"), "1: 'End Namespace' without the start of its block\n");
    EXPECT_EQ(errors("Namespace\nEnd Namespace"), "1: Expected the name of the namespace\n");
    EXPECT_EQ(errors("Namespace A.For\nEnd Namespace"), "1: 'For' is a word of the language, use another name\n");
    EXPECT_EQ(errors("If 1 Then Namespace A"), "1: A Namespace can't be inside of a procedure or block\n");
    // The end of the block before it is missing.
    EXPECT_EQ(errors("Sub S()\nNamespace A\nEnd Namespace"), "2: Missing 'End Sub' for the 'Sub' in line 1\n");
    EXPECT_EQ(errors("Namespace A\nSub S()\nEnd Namespace"), "3: Missing 'End Sub' for the 'Sub' in line 2\n");
}

TEST(ScriptParserTests, UsingAndPaths) {
    const auto parsed = parse("Using A, .B, ..C.D.Next");
    std::string paths;
    for (const auto& item : first<UsingStatement>(parsed).items) {
        paths += item.path + " ";
    }
    EXPECT_EQ(paths, "A .B .C.D.Next ");
    EXPECT_EQ(expression("..a.b + .c(1)"), "(.a.b + .c(1))");
    EXPECT_EQ(first<DimStatement>(parse("Dim a As ..B.C")).variables[0].typeName->record, ".B.C");
    EXPECT_EQ(first<ForStatement>(parse("For A.i = 1 To 2 : Next a.I")).name, "A.i");
    EXPECT_EQ(calls("..Show 1, 2"), ".Show(1,2)");
    EXPECT_EQ(errors("ReDim ..a(1)\nErase .a, ..b\nInput #1, ..a"), "");
    EXPECT_EQ(errors("Using A,"), "1: Expected the name of a namespace\n");
    EXPECT_EQ(errors("Using A."), "1: Expected a name after '.'\n");
    EXPECT_EQ(errors("Print ."), "1: Expected a name after '.'\n");
    EXPECT_EQ(errors("...a = 1"), "1: Expected a statement\n");
    EXPECT_EQ(errors("Print Using \"##\"; 1\nPrint #1, Using \"##\"; 1"), "1: Scripts have no 'Print Using'. Join the text with '&'\n2: Scripts have no 'Print Using'. Join the text with '&'\n");
}

TEST(ScriptParserTests, Assignments) {
    const auto parsed = parse("a(1).b = c = 2");
    EXPECT_EQ(show(first<AssignStatement>(parsed).target), "a(1).b");
    EXPECT_EQ(show(first<AssignStatement>(parsed).value), "(c = 2)");
    EXPECT_FALSE(first<AssignStatement>(parsed).op);
    EXPECT_EQ(first<AssignStatement>(parse("a += 1")).op, BinaryOperator::Add);
    EXPECT_EQ(first<AssignStatement>(parse("a &= 1")).op, BinaryOperator::Concat);
    EXPECT_EQ(first<AssignStatement>(parse("a \\= 1")).op, BinaryOperator::IntegerDivide);
}

TEST(ScriptParserTests, CallsWithAndWithoutParentheses) {
    const auto call = [](const std::string_view source) { return show(first<CallStatement>(parse(source)).call); };
    EXPECT_EQ(call("Foo"), "Foo");
    EXPECT_EQ(call("Foo()"), "Foo()");
    EXPECT_EQ(call("Foo(1, 2)"), "Foo(1,2)");
    EXPECT_EQ(call("Foo 1, 2"), "Foo(1,2)");
    EXPECT_EQ(call("Foo (1), 2"), "Foo(1,2)");
    EXPECT_EQ(call("Foo (1) + 1, 2"), "Foo((1 + 1),2)");
    EXPECT_EQ(call("Foo -1"), "Foo((- 1))");
    EXPECT_EQ(call("App.Define \"x\", a(1).b"), "App.Define(\"x\",a(1).b)");
}

TEST(ScriptParserTests, If) {
    const auto parsed = parse("If a Then\nPrint 1\nElseIf b Then\nPrint 2\nPrint 3\nElse\nPrint 4\nEnd If\nPrint 5");
    const auto& statement = first<IfStatement>(parsed);
    ASSERT_EQ(statement.branches.size(), 2U);
    EXPECT_EQ(statement.branches[1].body.size(), 2U);
    EXPECT_EQ(statement.otherwise.size(), 1U);
    EXPECT_EQ(parsed.program.main.body.size(), 2U);
    EXPECT_EQ(first<IfStatement>(parse("If a Then : Print 1\nEndIf")).branches[0].body.size(), 1U);
}

TEST(ScriptParserTests, IfOnOneLine) {
    const auto parsed = parse("If a Then Print 1 : Print 2 Else Print 3 : Print 4\nPrint 5");
    EXPECT_EQ(first<IfStatement>(parsed).branches[0].body.size(), 2U);
    EXPECT_EQ(first<IfStatement>(parsed).otherwise.size(), 2U);
    EXPECT_EQ(parsed.program.main.body.size(), 2U);

    // `Else` belongs to the inner `If`.
    const auto nested = parse("If a Then If b Then Print 1 Else Print 2");
    EXPECT_TRUE(first<IfStatement>(nested).otherwise.empty());

    const auto loop = parse("If a Then For i As Integer = 1 To 2 : Print i; : Next : Print 3 Else Print 4");
    EXPECT_EQ(first<IfStatement>(loop).branches[0].body.size(), 2U);
}

TEST(ScriptParserTests, Select) {
    const auto parsed = parse("Select Case a\nCase 1, 3 To 5, Is >= 7\nPrint 1\nCase Else\nPrint 2\nEnd Select");
    const auto& statement = first<SelectStatement>(parsed);
    ASSERT_EQ(statement.cases.size(), 1U);
    const auto& tests = statement.cases[0].tests;
    ASSERT_EQ(tests.size(), 3U);
    EXPECT_EQ(tests[0].upper, nullptr);
    EXPECT_EQ(show(tests[1].upper), "5");
    EXPECT_EQ(tests[2].op, BinaryOperator::GreaterEqual);
    EXPECT_EQ(statement.otherwise.size(), 1U);
}

TEST(ScriptParserTests, Loops) {
    const auto loop = parse("For i As Integer = 1 To 9 Step 2\nPrint i\nNext i");
    EXPECT_EQ(show(first<ForStatement>(loop).step), "2");
    EXPECT_EQ(first<ForStatement>(loop).typeName->base, BaseType::Integer);
    EXPECT_FALSE(first<ForStatement>(parse("For i = 1 To 9 : Next")).typeName);

    EXPECT_EQ(first<ForStatement>(parse("For each = 1 To 2 : Next")).name, "each");
    EXPECT_EQ(errors("For Each x In list\nPrint x\nNext"), "1: Like FreeBASIC, scripts have no 'For Each'. Count with 'For i As Integer = 0 To UBound(list)'\n");

    EXPECT_TRUE(first<LoopStatement>(parse("While a\nWend")).isWhile);
    EXPECT_TRUE(first<LoopStatement>(parse("Do Until a\nLoop")).before->isUntil);
    EXPECT_FALSE(first<LoopStatement>(parse("Do\nLoop While a")).after->isUntil);
    EXPECT_FALSE(first<LoopStatement>(parse("Do\nLoop")).after);
}

TEST(ScriptParserTests, Print) {
    using enum PrintStatement::Separator;
    const auto parsed = parse("Print 1; ; 2, , \"x\";");
    const auto& items = first<PrintStatement>(parsed).items;
    ASSERT_EQ(items.size(), 5U);
    EXPECT_EQ(items[1].value, nullptr);
    EXPECT_EQ(items[1].separator, Semicolon);
    EXPECT_EQ(items[3].separator, Comma);
    EXPECT_EQ(items[4].separator, Semicolon);
    EXPECT_TRUE(first<PrintStatement>(parse("Print")).items.empty());
    EXPECT_EQ(first<PrintStatement>(parse("? 1")).items[0].separator, None);
}

TEST(ScriptParserTests, Open) {
    EXPECT_EQ(calls("Open \"a\" For Input As #1"), R"(Open("a","input","","ascii",1))");
    EXPECT_EQ(calls("open a & \"x\" for output as f"), R"(Open((a & "x"),"output","","ascii",f))");
    EXPECT_EQ(calls("Open \"a\" For Append Encoding \"utf8\" As #1"), R"(Open("a","append","","utf8",1))");
    EXPECT_EQ(calls("Open \"a\" For Binary Access Read As #1"), R"(Open("a","binary","read","ascii",1))");
    EXPECT_EQ(calls("Open \"a\" For Binary Access Read Write As #1"), R"(Open("a","binary","read write","ascii",1))");
    EXPECT_EQ(expression("Open(\"a\" For Binary Access Write As #1)"), R"(Open("a","binary","write","ascii",1))");
    EXPECT_EQ(expression("Open(\"a\", For Input, As #1) = 0"), R"((Open("a","input","","ascii",1) = 0))");
    EXPECT_EQ(calls("Open Pipe \"dir\" For Input As #1"), R"(Open Pipe("dir","input",1))");
    EXPECT_EQ(calls("Open Pipe \"dir\" For Binary Access Write As #1"), R"(Open Pipe("dir","output",1))");
    EXPECT_EQ(expression("Open Pipe(\"dir\" For Output As #1)"), R"(Open Pipe("dir","output",1))");
    EXPECT_EQ(calls("Open pipe For Input As #1"), R"(Open(pipe,"input","","ascii",1))");

    EXPECT_EQ(calls("Open \"a\" As #1"), "Expected 'For' and a mode such as 'Input', found 'As'");
    EXPECT_EQ(calls("Open \"a\" For Reading As #1"), "Expected Input, Output, Append or Binary, found 'Reading'");
    EXPECT_EQ(calls("Open \"a\" For Random As #1"), "Scripts have no 'Random' files, use 'Binary'");
    EXPECT_EQ(calls("Open \"a\" For Binary Lock Read As #1").empty(), false);
    EXPECT_EQ(calls("Open \"a\" For Binary Shared As #1"), "Scripts can't lock files, leave out 'Shared'");
    EXPECT_EQ(calls("Open Com \"COM1:\" As #1"), "Scripts can't open devices such as 'Com'");
    EXPECT_EQ(calls("Open Pipe \"dir\" For Append As #1").empty(), false);
}

TEST(ScriptParserTests, FileStatements) {
    EXPECT_EQ(calls("Close"), "Close() ");
    EXPECT_EQ(calls("Close #1, 2"), "Close(1) Close(2) ");
    EXPECT_EQ(expression("Close(#1)"), "Close(1)");
    EXPECT_EQ(expression("Close()"), "Close()");
    EXPECT_EQ(calls("Print #1, a; b, c"), R"(1: Print #(a,";") Print #(b,",") Print #(c,"") )");
    EXPECT_EQ(calls("Print #f, a;"), R"(f: Print #(a,";") )");
    EXPECT_EQ(calls("Print #1,"), R"(1: Print #("","") )");
    EXPECT_EQ(calls("Write #1, a, b"), R"(1: Write #(a,",") Write #(b,"") )");
    EXPECT_EQ(calls("Input #1, a, b(1), c.d"), "1: Input #(a) Input #(b(1)) Input #(c.d) ");
    EXPECT_EQ(calls("Line Input #1, a"), "1: Line Input #(a) ");
    EXPECT_EQ(calls("Get #1, , a"), "Get(1,0,a)");
    EXPECT_EQ(calls("Get #1, 5, a, , n"), "Get(1,5,a,n)");
    EXPECT_EQ(calls("Put 1, 5, a & b"), "Put(1,5,(a & b))");
    EXPECT_EQ(expression("Get(#1, , a)"), "Get(1,0,a)");
    EXPECT_EQ(calls("Seek #1, 5"), "Seek #(1,5)");
    EXPECT_EQ(expression("Seek(1)"), "Seek(1)");
    EXPECT_EQ(expression("Input(5, #1)"), "Input(5,1)");
    EXPECT_FALSE(first<PrintStatement>(parse("Print 1, 2")).isWrite);
    EXPECT_TRUE(first<PrintStatement>(parse("Write 1, 2")).isWrite);

    EXPECT_EQ(calls("Print #1"), "Expected ','");
    EXPECT_EQ(calls("Input name"), "Scripts can't ask for input. 'Input #1, name' reads from a file");
    EXPECT_EQ(calls("Line Input name"), "Scripts can't ask for input. 'Line Input #1, text' reads from a file");
    EXPECT_EQ(calls("Input #1, 5"), "Expected a variable");
    EXPECT_EQ(calls("Get #1, , a, 5"), "'Get' takes one value or a whole array, leave out the amount");
    EXPECT_EQ(calls("Write #1, 1; 2"), "Expected the end of the statement");
    EXPECT_EQ(errors("Print Input(5)\nPrint 1"), "1: Scripts can't ask for input. 'Input(5, #1)' reads from a file\n");
}

TEST(ScriptParserTests, ArrayStatements) {
    const auto parsed = parse("ReDim Preserve a(5), b(1 To 2) As String, (c(1).d.e)(9), f.g(0)");
    const auto& statement = first<ReDimStatement>(parsed);
    EXPECT_TRUE(statement.isPreserve);
    ASSERT_EQ(statement.items.size(), 4U);
    EXPECT_EQ(show(statement.items[0].array), "a");
    EXPECT_EQ(show(statement.items[1].bounds.lower), "1");
    EXPECT_EQ(show(statement.items[2].array), "c(1).d.e");
    EXPECT_EQ(show(statement.items[2].bounds.upper), "9");
    EXPECT_EQ(show(statement.items[3].array), "f.g");
    EXPECT_EQ(first<EraseStatement>(parse("Erase a, b.c")).arrays.size(), 2U);
    EXPECT_EQ(errors("ReDim a()"), "1: 'ReDim' needs the bounds of the array\n");
    EXPECT_EQ(errors("ReDim a(1).b(5)"), "1: 'ReDim' needs parentheses around an array that is found with an index, as in 'ReDim (a(1).b)(5)'\n");
}

TEST(ScriptParserTests, Procedures) {
    const auto parsed = parse(R"(Sub Foo(a As Integer, ByRef b() As String, ByVal c As String = "x")
    Return
End Sub
Function Bar As String
    Function = 5
    Exit Function
End Function
Print 1)");
    ASSERT_TRUE(parsed.errors.empty()) << parsed.errors[0].message;
    ASSERT_EQ(parsed.program.procedures.size(), 2U);
    const auto& foo = *parsed.program.procedures[0];
    ASSERT_EQ(foo.parameters.size(), 3U);
    EXPECT_FALSE(foo.parameters[0].isByRef);
    ASSERT_TRUE(foo.parameters[1].container);
    EXPECT_EQ(foo.parameters[1].container->base, BaseType::None);
    EXPECT_EQ(foo.parameters[1].isByRef, true);
    EXPECT_EQ(show(foo.parameters[2].defaultValue), "\"x\"");
    const auto& bar = *parsed.program.procedures[1];
    EXPECT_TRUE(errors("Function Bar As String()\nEnd Function").empty());
    EXPECT_EQ(std::get<ReturnStatement>(bar.body[0]->node).form, ReturnStatement::Form::SetResult);
    EXPECT_EQ(parsed.program.main.body.size(), 3U);
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

TEST(ScriptParserTests, ContinuesAfterErrors) {
    EXPECT_EQ(errors("Print 1\nPrint 2\nPrint +\nPrint 4\n\n\n\n\nDim 5 As Integer"), "3: Expected a value\n9: Expected a name\n");
    EXPECT_EQ(errors("Print 1 2"), "1: Expected the end of the statement\n");
    EXPECT_EQ(errors("If a = 0 Print 1\nPrint 2"), "1: Expected 'Then', found 'Print'\n");
    EXPECT_EQ(errors("For i = 1 Too 3\nPrint i\nNext"), "1: Expected 'To', found 'Too'\n");
    EXPECT_EQ(errors("Sub Foo(a As Long)\nPrint a\nEnd Sub"), "1: Scripts don't support 'Long': use Integer, which has 64 bits\n");
    EXPECT_EQ(errors("Dim next As Integer"), "1: 'next' is a word of the language, use another name\n");
}

TEST(ScriptParserTests, RemembersNamesInBrokenLines) {
    const auto parsed = parse("Dim count As Long\nUnion Colors\nRed As Integer\nEnd Union");
    EXPECT_EQ(parsed.errors.size(), 2U);
    EXPECT_TRUE(parsed.program.namesInBrokenLines.contains("count"));
    EXPECT_TRUE(parsed.program.namesInBrokenLines.contains("red"));
}

TEST(ScriptParserTests, ReportsMissingEnds) {
    EXPECT_EQ(errors("\nIf a Then\nPrint 1"), "3: Missing 'End If' for the 'If' in line 2\n");
    EXPECT_EQ(errors("For i = 1 To 2\nPrint 1"), "2: Missing 'Next' for the 'For' in line 1\n");
    EXPECT_EQ(errors("Do\nPrint 1"), "2: Missing 'Loop' for the 'Do' in line 1\n");
    EXPECT_EQ(errors("While 1\nPrint 1"), "2: Missing 'Wend' for the 'While' in line 1\n");
    EXPECT_EQ(errors("Select Case a\nCase 1"), "2: Missing 'End Select' for the 'Select Case' in line 1\n");
    EXPECT_EQ(errors("Type A\nb As Integer"), "2: Missing 'End Type' for the 'Type' in line 1\n");
    // The inner block is the incomplete one.
    EXPECT_EQ(errors("For i = 1 To 2\nIf a Then\nPrint 1\nNext\nPrint 2"), "4: Missing 'End If' for the 'If' in line 2\n");
    EXPECT_EQ(errors("Sub A\nPrint 1\nSub B\nEnd Sub"), "3: Missing 'End Sub' for the 'Sub' in line 1\n");
}

TEST(ScriptParserTests, ReportsUnexpectedEnds) {
    EXPECT_EQ(errors("Next\nEnd If\nPrint 1"), "1: 'Next' without the start of its block\n2: 'End If' without the start of its block\n");
    EXPECT_EQ(errors("If a Then\nElse\nElse\nEnd If"), "3: 'Else' after the 'Else' of the 'If' in line 1\n");
    EXPECT_EQ(errors("Select Case a\nCase Else\nCase 1\nEnd Select"), "3: 'Case Else' has to be the last one\n");
    EXPECT_EQ(errors("For i = 1 To 2\nNext j"), "2: 'Next' names 'j', but the 'For' in line 1 uses 'i'\n");
}

TEST(ScriptParserTests, RefusesEveryUnsupportedWord) {
    for (const auto& word : reservedWords()) {
        if (word.kind != TokenKind::Refused) {
            continue;
        }
        const auto parsed = parse(std::string { word.text } + " x");
        ASSERT_FALSE(parsed.errors.empty()) << word.text;
        EXPECT_EQ(parsed.errors[0].code, ErrorCode::Unsupported) << word.text;
        EXPECT_NE(parsed.errors[0].message.find(word.hint), std::string::npos) << word.text;
    }
}

TEST(ScriptParserTests, RefusedBlocksAreReportedOnce) {
    EXPECT_EQ(errors("With a\n.b = 1\n.c = 2\nEnd With\nPrint 1"), "1: Scripts don't support 'With': repeat the name of the variable\n");
    EXPECT_EQ(errors("Scope : Print 1 : End Scope\nPrint +"), "1: Scripts don't support 'Scope': use a procedure\n2: Expected a value\n");
    EXPECT_EQ(errors("Private Sub A\nPrint 1\nEnd Sub"), "1: Scripts don't support 'private': leave it out\n");
}

TEST(ScriptParserTests, LimitsNesting) {
    const auto code = [](const std::string& source) {
        const auto parsed = parse(source);
        return parsed.errors.size() == 1 ? parsed.errors[0].code : ErrorCode::HostError;
    };
    EXPECT_EQ(code("Print " + std::string(100'000, '(')), ErrorCode::NestedTooDeeply);
    EXPECT_EQ(code("Print " + std::string(100'000, '-') + "1"), ErrorCode::NestedTooDeeply);

    std::string sum = "Print 1";
    std::string members = "Print a";
    std::string blocks;
    for (int count = 0; count < 100'000; count++) {
        sum += "+1";
        members += ".b";
        blocks += "If a Then\n";
    }
    EXPECT_EQ(code(sum), ErrorCode::NestedTooDeeply);
    EXPECT_EQ(code(members), ErrorCode::NestedTooDeeply);
    EXPECT_EQ(parse(blocks).errors.at(0).code, ErrorCode::NestedTooDeeply);

    // What only gets longer can have more than what is nested.
    const auto parentheses = [](const std::size_t count) { return "Print " + std::string(count, '(') + "1" + std::string(count, ')'); };
    EXPECT_TRUE(parse(parentheses(98)).errors.empty());
    EXPECT_EQ(code(parentheses(100)), ErrorCode::NestedTooDeeply);
    EXPECT_TRUE(parse(sum.substr(0, sizeof("Print 1") - 1 + (std::size_t { 2 } * 190))).errors.empty());
}

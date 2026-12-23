//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptTestSupport.hpp"

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

using Codes = std::vector<ErrorCode>;
const Codes kNone {};

/// A host with names in namespaces, as FBIde will have.
auto makeHost(std::string* opened = nullptr) -> std::shared_ptr<const Environment> {
    return makeEnvironment([&](Environment& env) {
        env.constant("App.Version", "1.0");
        env.constant("App.Editor.Tabs", 4);
        env.constant("Tool.Version", "2.0");
        env.function("App.Editor.Open", { "path" }, [opened](const std::string& path) {
            if (opened != nullptr) {
                *opened = path;
            }
        });
    });
}

} // namespace

// ---------------------------------------------------------------------------
// Declarations
// ---------------------------------------------------------------------------

TEST(ScriptNamespaceTests, SameNameInTwoNamespaces) {
    EXPECT_EQ(run("Namespace Debug\nFunction Folder() As String\nReturn \"bin/debug\"\nEnd Function\nEnd Namespace\n"
                  "Namespace Release\nFunction Folder() As String\nReturn \"bin/release\"\nEnd Function\nEnd Namespace\n"
                  "Print Debug.Folder(); \" \"; Release.Folder()"),
        "bin/debug bin/release\n");
}

TEST(ScriptNamespaceTests, AllKindsOfDeclarations) {
    EXPECT_EQ(run("Namespace A\nConst k = 3\nType T\nn As Integer\nlist(1 To 2) As Integer\nEnd Type\nDim items(k) As T\nDim n As Integer = k * 2\nVar v = 1.5\nDim Shared s As Integer = -1\n"
                  "Function Make(n As Integer = k) As T\nDim t As T\nt.n = n\nt.list(2) = n + 1\nReturn t\nEnd Function\nEnd Namespace\n"
                  "Dim t As A.T = A.Make()\nA.items(2) = A.Make(7)\nA.items(1).n = 9\n"
                  "Print t.n; t.list(2); A.items(2).list(2); A.items(1).n; UBound(A.items); A.n; A.v; A.s; A.k"),
        " 3 4 8 9 3 6 1.5-1 3\n");
}

TEST(ScriptNamespaceTests, SeveralParts) {
    EXPECT_EQ(run("Namespace Report\nDim count As Integer = 1\nEnd Namespace\nNamespace report\nSub Add()\ncount += 1\nPrint count\nEnd Sub\nEnd Namespace\nReport.Add()\nREPORT.ADD\nPrint Report.count"), " 2\n 3\n 3\n");
}

TEST(ScriptNamespaceTests, NamespacesInEachOther) {
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 1\nNamespace B\nDim y As Integer = 2\nSub Show()\nPrint x; y; A.x; B.y; A.B.y\nEnd Sub\nEnd Namespace\nSub Show()\nPrint x; B.y\nEnd Sub\nEnd Namespace\nA.B.Show\nA.Show()"), " 1 2 1 2 2\n 1 2\n");
    EXPECT_EQ(run("Namespace A.B\nDim x As Integer = 5\nEnd Namespace\nNamespace A\nNamespace B.C\nDim y As Integer = 6\nEnd Namespace\nEnd Namespace\nPrint A.B.x; A.B.C.y"), " 5 6\n");
    EXPECT_EQ(run("Namespace A\nNamespace A\nDim x As Integer = 1\nEnd Namespace\nEnd Namespace\nPrint A.A.x"), " 1\n");
    EXPECT_EQ(run("Namespace A : Dim x As Integer = 3 : End Namespace\nPrint A.x"), " 3\n");
}

TEST(ScriptNamespaceTests, OnlyDeclarations) {
    EXPECT_EQ(check("Namespace A\nPrint \"x\"\nEnd Namespace"), "2,1: A Namespace has only declarations, such as Dim, Const, Type, Sub and Function\n");
    EXPECT_EQ(codes("Namespace A\nDim x As Integer\nx = 1\nEnd Namespace\nPrint A.x"), Codes { ErrorCode::MisplacedStatement });
    EXPECT_EQ(codes("Namespace A\nNamespace B\nIf 1 Then Print 1\nEnd Namespace\nEnd\nEnd Namespace"), (Codes { ErrorCode::MisplacedStatement, ErrorCode::MisplacedStatement }));
}

TEST(ScriptNamespaceTests, NamesAreDeclaredInside) {
    const std::string message = ": Names are declared inside of their namespace, between 'Namespace A' and 'End Namespace'\n";
    const std::string space = "Namespace A : End Namespace\n";
    EXPECT_EQ(check(space + "Dim A.x As Integer"), "2,6" + message);
    EXPECT_EQ(check(space + "Var A.x = 1"), "2,6" + message);
    EXPECT_EQ(check(space + "Const A.x = 1"), "2,8" + message);
    EXPECT_EQ(check(space + "Type A.T\nx As Integer\nEnd Type"), "2,7" + message);
    EXPECT_EQ(check(space + "Sub A.Show()\nEnd Sub"), "2,6" + message);
    EXPECT_EQ(check(space + "Function A.Show() As Integer\nReturn 1\nEnd Function"), "2,11" + message);
    EXPECT_EQ(check(space + "For A.i As Integer = 1 To 2\nNext"), "2,5: 'For ... As' declares a variable, which can't be in a namespace\n");
}

TEST(ScriptNamespaceTests, NameIsTaken) {
    EXPECT_EQ(check("Namespace Files\nEnd Namespace\nDim files As Integer"), "3,5: The name 'files' is already used\n");
    EXPECT_EQ(codes("Const A = 1\nNamespace A\nEnd Namespace"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Type A\nx As Integer\nEnd Type\nNamespace A\nEnd Namespace"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Sub A\nEnd Sub\nNamespace A\nEnd Namespace"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Namespace A\nEnd Namespace\nSub S(a As Integer)\nEnd Sub"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Namespace A\nSub A()\nEnd Sub\nEnd Namespace"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Namespace A\nDim x As Integer\nEnd Namespace\nNamespace A\nConst X = 1\nEnd Namespace"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Namespace A\nType T\nx As Integer\nEnd Type\nType T\nx As Integer\nEnd Type\nEnd Namespace"), Codes { ErrorCode::DuplicateName });
    EXPECT_EQ(codes("Namespace A\nNamespace B\nEnd Namespace\nEnd Namespace\nDim B As Integer"), kNone);
}

// ---------------------------------------------------------------------------
// Variables
// ---------------------------------------------------------------------------

TEST(ScriptNamespaceTests, VariablesAreShared) {
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 7\nEnd Namespace\nSub S()\nPrint A.x\nA.x += 1\nEnd Sub\nS\nPrint A.x"), " 7\n 8\n");
}

TEST(ScriptNamespaceTests, ArraysOfANamespace) {
    EXPECT_EQ(run("Namespace A\nDim list() As Integer\nSub Fill(l() As Integer)\nReDim Preserve l(3)\nl(3) = 5\nEnd Sub\nEnd Namespace\nReDim A.list(1)\nA.list(1) = 4\nA.Fill A.list()\nPrint UBound(A.list); A.list(1); A.list(3)\nErase A.list\nPrint UBound(A.list)"), " 3 4 5\n-1\n");
    EXPECT_EQ(run("Namespace A\nDim list(1 To 3) As Integer = {1, 2, 3}\nEnd Namespace\nPrint A.list(3)"), " 3\n");
}

TEST(ScriptNamespaceTests, LoopWithAVariableOfANamespace) {
    EXPECT_EQ(run("Namespace A\nDim i As Integer\nEnd Namespace\nFor A.i = 1 To 2\nNext A.i\nPrint A.i\nUsing A\nFor i = 1 To 5\nNext i\nPrint A.i"), " 3\n 6\n");
    EXPECT_EQ(check("Type T\nx As Integer\nEnd Type\nDim p As T\nFor p.x = 1 To 2 : Next"), "5,5: 'For' needs a variable, 'p.x' isn't one\n");
    EXPECT_EQ(codes("Namespace A\nConst k = 1\nEnd Namespace\nFor A.k = 1 To 2 : Next"), Codes { ErrorCode::NotAssignable });
    EXPECT_EQ(codes("Namespace A\nDim i As Integer\nEnd Namespace\nFor A.i = 1 To 2 : Next i"), Codes { ErrorCode::SyntaxError });
}

TEST(ScriptNamespaceTests, FirstValuesAreConstant) {
    EXPECT_EQ(check("Function F() As Integer\nReturn 1\nEnd Function\nNamespace A\nDim x As Integer = F()\nEnd Namespace"), "5,20: The value of 'x' in a namespace has to be a constant\n");
    EXPECT_EQ(codes("Dim n As Integer = 3\nNamespace A\nDim list(n) As Integer\nEnd Namespace"), Codes { ErrorCode::NotConstant });
    EXPECT_EQ(codes("Dim n As Integer = 3\nNamespace A\nDim list(1 To 2) As Integer = {1, n}\nEnd Namespace"), Codes { ErrorCode::NotConstant });
    EXPECT_EQ(run("Namespace A\nDim text As String = \"a\" & 1\nEnd Namespace\nPrint A.text"), "a1\n");
}

TEST(ScriptNamespaceTests, FirstValuesAreSetBeforeTheProgramStarts) {
    EXPECT_EQ(run("Space1.Show()\nSpace1.count = 8\nNamespace Space1\nDim count As Integer = 5\nNamespace Inner\nDim list(2) As Integer = {1, 2, 3}\nEnd Namespace\nSub Show()\nPrint count; Inner.list(2)\nEnd Sub\nEnd Namespace\nSpace1.Show()"),
        "2,8: Unknown name 'count' in 'Space1'\n");
    EXPECT_EQ(run("Space1.Show()\nNamespace Space1\nDim count As Integer = 5\nNamespace Inner\nDim list(2) As Integer = {1, 2, 3}\nEnd Namespace\nSub Show()\nPrint count; Inner.list(2)\ncount += 1\nEnd Sub\nEnd Namespace\nSpace1.Show()"),
        " 5 3\n 6 3\n");
}

// ---------------------------------------------------------------------------
// Finding names
// ---------------------------------------------------------------------------

TEST(ScriptNamespaceTests, ClosestNameWins) {
    EXPECT_EQ(run("Dim Shared x As Integer = 1\nNamespace A\nDim x As Integer = 2\nSub S()\nPrint x; .x; ..x; A.x\nDim x As Integer = 3\nPrint x; ..x; A.x\nEnd Sub\nEnd Namespace\nA.S"), " 2 1 1 2\n 3 1 2\n");
    EXPECT_EQ(run("Sub S()\nPrint \"global\"\nEnd Sub\nNamespace A\nSub S()\nPrint \"A\"\nEnd Sub\nSub T()\nS\n.S\n..S()\nEnd Sub\nEnd Namespace\nA.T"), "A\nglobal\nglobal\n");
    EXPECT_EQ(run("Dim Shared x As Integer = 1\nSub P(n As Integer)\nPrint n\nEnd Sub\nNamespace A\nDim x As Integer = 2\nSub S()\n.x = 5\n..x += 1\n..P 3\n.P(4)\nPrint x; ..x\nEnd Sub\nEnd Namespace\nA.S"), " 3\n 4\n 2 6\n");
    EXPECT_EQ(run("Type T\nx As Integer\nEnd Type\nNamespace A\nType T\ny As Integer\nz As Integer\nEnd Type\nSub S()\nDim p As T, q As ..T, r As .T\np.z = 1 : q.x = 2 : r.x = 3\nPrint p.z; q.x; r.x\nEnd Sub\nEnd Namespace\nA.S"), " 1 2 3\n");
}

TEST(ScriptNamespaceTests, NamesOfTheLibrary) {
    EXPECT_EQ(run("Namespace A\nFunction Left(s As String, n As Integer) As String\nReturn \"mine\"\nEnd Function\nSub S()\nPrint Left(\"abc\", 1); ..Right(\"abc\", 1)\nEnd Sub\nEnd Namespace\nA.S\nPrint Left(\"abc\", 1)"), "minec\na\n");
}

TEST(ScriptNamespaceTests, UnknownNames) {
    EXPECT_EQ(check("Namespace A\nDim x As Integer\nEnd Namespace\nPrint x; A.y; B.x"), "4,7: Unknown name 'x'\n4,12: Unknown name 'y' in 'A'\n4,15: Unknown name 'B'\n");
    EXPECT_EQ(check("Namespace A\nEnd Namespace\nDim v As A.T"), "3,10: Unknown type 'A.T'\n");
    EXPECT_EQ(check("Namespace A\nEnd Namespace\nPrint A"), "3,7: 'A' is a namespace. Write a name in it, as in 'A.Name'\n");
    EXPECT_EQ(codes("Namespace A\nEnd Namespace\nA = 1"), Codes { ErrorCode::WrongUse });
    // The first part decides, there is no second try further out.
    EXPECT_EQ(check("Namespace A\nDim x As Integer\nEnd Namespace\nNamespace B\nNamespace A\nEnd Namespace\nSub S()\nPrint A.x; ..A.x\nEnd Sub\nEnd Namespace"), "8,9: Unknown name 'x' in 'A'\n");
}

TEST(ScriptNamespaceTests, WrongUseOfNames) {
    EXPECT_EQ(check("Namespace A\nConst k = 1\nSub S()\nEnd Sub\nEnd Namespace\nA.k = 2\nA.S = 1\nPrint A.S()"), "6,1: 'k' is a constant and can't be changed\n7,1: 'A.S' is a procedure and can't be changed\n8,7: A Sub has no result\n");
    EXPECT_EQ(check("Namespace A\nType T\nx As Integer\nEnd Type\nEnd Namespace\nType T\nx As Integer\nEnd Type\nDim p As A.T\nDim q As T = p"), "10,14: The value of 'q' has to be T, not A.T\n");
    EXPECT_EQ(codes("Namespace A\nType T\nnext1 As T\nEnd Type\nEnd Namespace"), Codes { ErrorCode::WrongUse });
}

TEST(ScriptNamespaceTests, BrokenLinesAreNotReportedAgain) {
    EXPECT_EQ(codes("Namespace A\nDim n As Long\nEnd Namespace\nA.n = 1\nPrint A.n"), Codes { ErrorCode::Unsupported });
    EXPECT_EQ(codes("Namespace A Alias \"b\"\nDim n As Integer\nEnd Namespace\nA.n = 1"), Codes { ErrorCode::Unsupported });
    EXPECT_EQ(codes("Namespace\nDim n As Integer\nEnd Namespace\nn = 1"), Codes { ErrorCode::SyntaxError });
}

// ---------------------------------------------------------------------------
// Using
// ---------------------------------------------------------------------------

TEST(ScriptNamespaceTests, Using) {
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 2\nConst k = 4\nSub S(n As Integer = k)\nPrint \"S\"; n\nEnd Sub\nType T\nf As Integer\nEnd Type\nNamespace B\nDim y As Integer = 5\nEnd Namespace\nEnd Namespace\n"
                  "Using A\nConst m = k + 1\nPrint x; B.y\nS\nS m\nDim v As T\nv.f = x\nPrint v.f\nUsing A.B\nPrint y\nx = 9\nPrint A.x"),
        " 2 5\nS 4\nS 5\n 2\n 5\n 9\n");
}

TEST(ScriptNamespaceTests, UsingEndsWithItsBlock) {
    const std::string space = "Namespace A\nDim x As Integer = 2\nEnd Namespace\n";
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 2\nEnd Namespace\nSub S()\nUsing A\nPrint x\nEnd Sub\nS\nIf 1 Then\nUsing A\nPrint x\nEnd If\nIf 1 Then Using A : Print x"), " 2\n 2\n 2\n");
    EXPECT_EQ(check(space + "Sub S()\nUsing A\nPrint x\nEnd Sub\nPrint x"), "8,7: Unknown name 'x'\n");
    EXPECT_EQ(check(space + "If 1 Then\nUsing A\nEnd If\nPrint x"), "7,7: Unknown name 'x'\n");
    EXPECT_EQ(check(space + "Sub S()\nPrint x\nEnd Sub\nUsing A\nPrint x"), "5,7: Unknown name 'x'\n");
    EXPECT_EQ(codes("Namespace A\nType T\nx As Integer\nEnd Type\nEnd Namespace\nSub S(p As T)\nEnd Sub\nUsing A"), Codes { ErrorCode::UnknownName });
    EXPECT_EQ(codes("Namespace A\nType T\nx As Integer\nEnd Type\nEnd Namespace\nUsing A\nSub S(p As T)\nEnd Sub"), kNone);
}

TEST(ScriptNamespaceTests, UsingInANamespace) {
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 5\nEnd Namespace\nNamespace B\nUsing A\nSub S()\nPrint x\nEnd Sub\nEnd Namespace\nNamespace B\nSub T()\nPrint x\nEnd Sub\nNamespace C\nSub U()\nPrint x\nEnd Sub\nEnd Namespace\nEnd Namespace\nB.S\nB.T\nB.C.U\nPrint B.x\nUsing B\nPrint x"), " 5\n 5\n 5\n 5\n 5\n");
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 3\nEnd Namespace\nNamespace B\nDim y As Integer = 4\nUsing A\nEnd Namespace\nNamespace A\nUsing B\nEnd Namespace\nPrint A.y; B.x\nUsing A\nPrint x; y"), " 4 3\n 3 4\n");
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 1\nEnd Namespace\nNamespace B\nDim x As Integer = 2\nUsing A\nNamespace A\nDim x As Integer = 3\nEnd Namespace\nUsing ..A\nEnd Namespace\nPrint B.x"), " 2\n");
    EXPECT_EQ(run("Namespace A\nDim x As Integer = 1\nEnd Namespace\nNamespace B\nNamespace A\nDim x As Integer = 2\nEnd Namespace\nUsing ..A\nSub S()\nPrint x\nEnd Sub\nEnd Namespace\nB.S"), " 1\n");
}

TEST(ScriptNamespaceTests, NamesOfUsingComeLast) {
    EXPECT_EQ(run("Dim Shared x As Integer = 1\nNamespace A\nDim x As Integer = 2\nEnd Namespace\nUsing A\nPrint x; A.x\nSub S()\nUsing A\nPrint x\nDim x As Integer = 9\nPrint x\nEnd Sub\nS"), " 1 2\n 1\n 9\n");
    EXPECT_EQ(run("Namespace U\nDim x As Integer = 1\nEnd Namespace\nNamespace A\nDim x As Integer = 2\nNamespace B\nUsing U\nSub S()\nPrint x\nEnd Sub\nEnd Namespace\nEnd Namespace\nA.B.S"), " 2\n");
    EXPECT_EQ(run("Namespace A\nFunction Left(s As String, n As Integer) As String\nReturn \"mine\"\nEnd Function\nEnd Namespace\nUsing A\nPrint Left(\"abc\", 1); A.Left(\"abc\", 1)"), "amine\n");
}

TEST(ScriptNamespaceTests, AmbiguousNames) {
    const std::string spaces = "Namespace A\nConst Size = 1\nType T\nx As Integer\nEnd Type\nEnd Namespace\nNamespace B\nConst Size = 2\nType T\nx As Integer\nEnd Type\nEnd Namespace\n";
    EXPECT_EQ(check(spaces + "Using A, B\nPrint A.Size; B.Size"), "");
    EXPECT_EQ(check(spaces + "Using A, B\nPrint Size"), "14,7: 'Size' can be 'A.Size' or 'B.Size', write it with its namespace\n");
    EXPECT_EQ(codes(spaces + "Using A, B"), kNone);
    EXPECT_EQ(codes(spaces + "Using A\nSub S()\nUsing B\nPrint Size\nEnd Sub\nPrint Size"), Codes { ErrorCode::AmbiguousName });
    EXPECT_EQ(codes(spaces + "Using A\nUsing B\nDim v As T"), Codes { ErrorCode::AmbiguousName });
    EXPECT_EQ(codes(spaces + "Namespace C\nUsing A, B\nEnd Namespace\nPrint C.Size"), Codes { ErrorCode::AmbiguousName });
    EXPECT_EQ(codes(spaces + "Using A, A\nUsing a\nPrint Size"), kNone);
}

TEST(ScriptNamespaceTests, WrongUsing) {
    EXPECT_EQ(check("Using Foo"), "1,7: Unknown namespace 'Foo'\n");
    EXPECT_EQ(check("Dim n As Integer\nUsing n"), "2,7: 'n' isn't a namespace\n");
    EXPECT_EQ(check("Namespace A\nEnd Namespace\nUsing A, A.B"), "3,10: Unknown namespace 'A.B'\n");
    EXPECT_EQ(codes("Using Namespace A"), Codes { ErrorCode::SyntaxError });
}

// ---------------------------------------------------------------------------
// Namespaces of the host
// ---------------------------------------------------------------------------

TEST(ScriptNamespaceTests, HostHasNamespacesInEachOther) {
    std::string opened;
    const auto host = makeHost(&opened);
    EXPECT_EQ(run("Print App.Version; App.Editor.Tabs\nApp.Editor.Open(\"a.bas\")", host), "1.0 4\n");
    EXPECT_EQ(opened, "a.bas");
    EXPECT_EQ(run("Using App\nEditor.Open \"b.bas\"\nPrint Version; Editor.Tabs\nUsing App.Editor\nPrint Tabs", host), "1.0 4\n 4\n");
    EXPECT_EQ(opened, "b.bas");
    EXPECT_EQ(check("Print Version", host), "1,7: Unknown name 'Version'\n");
    EXPECT_EQ(check("Print App.Nothing; App.Editor.Nothing", host), "1,11: Unknown name 'Nothing' in 'App'\n1,31: Unknown name 'Nothing' in 'App.Editor'\n");
    EXPECT_EQ(check("Print App.Editor", host), "1,7: 'App.Editor' is a namespace. Write a name in it, as in 'App.Editor.Name'\n");
    EXPECT_EQ(check("App.Editor.Open(1)", host), "1,17: Argument 'path' of 'App.Editor.Open' has to be String, not Integer\n");
    EXPECT_EQ(check("Using App, Tool\nPrint Version", host), "2,7: 'Version' can be 'App.Version' or 'Tool.Version', write it with its namespace\n");
}

TEST(ScriptNamespaceTests, ScriptAddsToANamespaceOfTheHost) {
    const auto host = makeHost();
    EXPECT_EQ(run("Namespace App\nConst Title = \"FBIde\"\nSub Show()\nPrint Title; Version; Editor.Tabs\nEnd Sub\nEnd Namespace\nApp.Show\nPrint App.Title; App.Version\nUsing App\nPrint Title; Version", host), "FBIde1.0 4\nFBIde1.0\nFBIde1.0\n");
}

TEST(ScriptNamespaceTests, ScriptWinsOverTheHost) {
    const auto host = makeHost();
    EXPECT_EQ(run("Namespace App\nConst Version = \"mine\"\nEnd Namespace\nPrint App.Version; App.Editor.Tabs", host), "mine 4\n");
    EXPECT_EQ(run("Dim app As String = \"text\"\nPrint app", host), "text\n");
    // Also further out, or a new name of the host would change what this prints.
    EXPECT_EQ(run("Const Version = \"global\"\nNamespace App\nSub Show()\nPrint Version\nEnd Sub\nEnd Namespace\nApp.Show", host), "global\n");
    EXPECT_EQ(run("Namespace Mine\nConst Version = \"mine\"\nEnd Namespace\nUsing Mine, App\nPrint Version", host), "mine\n");
}

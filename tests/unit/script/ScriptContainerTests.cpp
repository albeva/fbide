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

/// Memory for one array of a million numbers, but not for two.
constexpr std::size_t kRoomForOne = 12'000'000;

/// Creates such an array, and gives it to the caller.
constexpr std::string_view kMake = R"(Function Make(count As Integer) As Integer()
    Dim list() As Integer
    ReDim list(count - 1)
    list(0) = 1
    Return list
End Function
)";

auto runInLittleMemory(const std::string& source, std::shared_ptr<const Environment> environment = makeEnvironment()) -> std::string {
    return runScript(std::string { kMake } + source, std::move(environment), { .memoryLimit = kRoomForOne }).output;
}

} // namespace

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

TEST(ScriptContainerTests, InRecords) {
    constexpr std::string_view kType = "Type MyType\nintmap(Integer) As Integer\nstrmap(String) As String\narr As Integer()\npath As String\nEnd Type\n";
    EXPECT_EQ(run(std::string { kType } + R"(Dim a As MyType
a.intmap(-5) = 7 : a.strmap("a") = "b" : ArrayAdd a.arr, 3 : ArrayAdd(a.arr, 4) : a.path = "p"
Dim b As MyType = a
b.arr(0) = 9 : b.intmap(-5) = 1 : b.strmap("a") &= "c" : b.path &= "q" : ArrayAdd b.arr, 5
Print a.arr(0); a.intmap(-5); a.strmap("a"); a.path; UBound(a.arr)
Print b.arr(0); b.intmap(-5); b.strmap("a"); b.path; UBound(b.arr))"),
        " 3 7bp 1\n 9 1bcpq 2\n");
}

TEST(ScriptContainerTests, InEachOther) {
    EXPECT_EQ(run("Dim m As Integer()(), row As Integer() = {1, 2, 3}\nArrayAdd m, row : row(0) = 5 : ArrayAdd m, row : m(1)(2) = 9 : m(1)(1) += 1\nPrint m(0)(0); m(1)(0); m(1)(1); m(1)(2); UBound(m(0)); UBound(m)"), " 1 5 3 9 2 1\n");
    EXPECT_EQ(run("Dim d(String) As Integer(Integer) : d(\"a\")(1) = 2 : d(\"b\")(1) += 3 : d(\"b\")(2) = d(\"a\")(1) : Print d(\"a\")(1); d(\"b\")(1); d(\"b\")(2); ArrayLen(d(\"b\"))"), " 2 3 2 2\n");
    // The order of the indexes is that of the type.
    EXPECT_EQ(run("Dim a() As Integer(String), b As Integer(String)()\nReDim a(1) : a(1)(\"x\") = 5 : ReDim (b(\"x\"))(2) : b(\"x\")(2) = 6\nPrint a(1)(\"x\"); b(\"x\")(2)"), " 5 6\n");
    EXPECT_EQ(run("Dim m(1) As Integer() : ReDim (m(0))(1 To 2) : m(0)(2) = 7 : ReDim Preserve (m(0))(1 To 4) : Swap m(0), m(1)\nPrint UBound(m(0)); LBound(m(1)); UBound(m(1)); m(1)(2) : Erase m(1) : Print UBound(m(1)); UBound(m)"), "-1 1 4 7\n-1 1\n");
}

TEST(ScriptContainerTests, ReferencesIntoThem) {
    EXPECT_EQ(run("Sub Add(list() As Integer, n As Integer) : ArrayAdd list, n : End Sub\nSub Inc(ByRef n As Integer) : n += 1 : End Sub\nDim g(String) As Integer(), row As Integer() = {1}\ng(\"x\") = row : Add g(\"x\"), 5 : Inc g(\"x\")(1) : Print g(\"x\")(0); g(\"x\")(1); UBound(row)\nAdd g(\"y\"), 1"), " 1 6 0\nerror 5: The dictionary has no 'y'\n");
    EXPECT_EQ(run("Dim m As String()() : ReDim m(0) : ReDim (m(0))(0)\nm(0)(0) = \"abc\" : Mid(m(0)(0), 2) = \"X\" : m(0)(0) &= \"!\" : Print m(0)(0) : m(0)(1) = \"\""), "aXc!\nerror 2: Index 1 is outside of the bounds 0 To 0\n");
}

TEST(ScriptContainerTests, FirstValues) {
    EXPECT_EQ(run("Dim a() As Integer = {1, 2}, b As Integer() = {3}, c() As Integer = a, d As Integer() = b\nVar e = a : a(0) = 9 : Print UBound(a); b(0); c(0); d(0); e(0)"), " 1 3 1 3 1\n");
    EXPECT_EQ(run("Dim Shared a As Integer(String)\nSub S\nDim b As Integer(String) = a\nb(\"x\") += 1 : Print b(\"x\"); ArrayLen(a);\nEnd Sub\nS : S"), " 1 0 1 0");
    EXPECT_EQ(check("Dim a(1) As Integer, b(1) As Integer = a"), "1,40: An array with bounds can only start with a list such as '{1, 2, 3}'. Leave out the bounds to copy another array\n");
    EXPECT_EQ(check("Dim a() As Integer, b As String() = a"), "1,37: The value of 'b' has to be String(), not Integer()\n");
}

TEST(ScriptContainerTests, WrongTypes) {
    EXPECT_EQ(check("Dim s As String * 10"), "1,17: A String has any length, leave out '*' and the number\n");
    EXPECT_EQ(check("Dim a As Integer()()()()()()()()"), "");
    EXPECT_EQ(codes("Dim a As Integer()()()()()()()()()"), std::vector { ErrorCode::NestedTooDeeply });
    EXPECT_EQ(codes("Dim a() As Integer()()()()()()()()"), std::vector { ErrorCode::NestedTooDeeply });
    EXPECT_EQ(check("Type T\nlist As T()\nEnd Type"), "2,9: A Type can't contain itself\n");
    EXPECT_EQ(check("Type T\nx As Integer\nEnd Type\nDim d As Integer(T)"), "4,18: The index of a dictionary has to be Boolean, Integer, Double, String or an Enum, not T\n");
}

TEST(ScriptContainerTests, WrongIndexes) {
    const auto check = [](const std::string& line) { return test::check("Function F(n As Integer) As Integer : Return n : End Function\nDim a() As Integer, m As Integer()()\n" + line); };
    EXPECT_EQ(check("Print a(0)(1)"), "3,7: 'a' gives Integer here, not an array\n");
    EXPECT_EQ(check("Print F(1)(2)"), "3,7: 'F' gives Integer here, not an array\n");
    EXPECT_EQ(check("Print m(0)"), "3,7: 'm' is an array and needs an index here\n");
    EXPECT_EQ(check("Print m(0)(1, 2)"), "3,7: Arrays have one dimension\n");
    EXPECT_EQ(check("Print m(0)(\"x\")"), "3,12: The index of 'm' has to be Integer, not String\n");
    EXPECT_EQ(check("m(0) = 1"), "3,8: The value of 'm' has to be Integer(), not Integer\n");
    std::string chain = "Print a";
    for (int index = 0; index < 5000; index++) {
        chain += "(0)";
    }
    EXPECT_EQ(codes("Dim a As Integer()\n" + chain), std::vector { ErrorCode::NestedTooDeeply });
    EXPECT_EQ(check("ReDim m(0)(5)"), "3,7: 'ReDim' needs parentheses around an array that is found with an index, as in 'ReDim (a(1).b)(5)'\n");
}

// ---------------------------------------------------------------------------
// Copies
// ---------------------------------------------------------------------------

TEST(ScriptContainerTests, CopiesAreIndependent) {
    EXPECT_EQ(run("Dim a(1 To 3) As Integer = {1, 2, 3}, b() As Integer\nb = a : b(2) = 7 : Print a(2); b(2); LBound(b) : a = a : Print a(3)\nReDim Preserve b(1 To 4) : Print UBound(a); UBound(b) : Swap a, b : Print UBound(a); a(2)"), " 2 7 1\n 3\n 3 4\n 4 7\n");
    EXPECT_EQ(run("Dim a(String) As Integer, b As Integer(String) : a(\"x\") = 1 : b = a : b(\"x\") = 2 : b(\"y\") = 3 : Print a(\"x\"); ArrayLen(a); b(\"x\"); ArrayLen(b) : Erase b(\"x\") : Print a(\"x\")"), " 1 1 2 2\n 1\n");
    EXPECT_EQ(run("Type T\nlist() As Integer\nEnd Type\nDim a As T, l As Integer() = {1} : a.list = l : l(0) = 2 : Dim b As T = a : b.list(0) = 3 : l = a.list : Print a.list(0); b.list(0); l(0)"), " 1 3 1\n");
}

/// Both share one array until one of them changes.
TEST(ScriptContainerTests, CopiesShareTheirMemory) {
    EXPECT_EQ(runInLittleMemory("Dim a() As Integer, b() As Integer, c As Integer()()\nReDim a(999999) : b = a : ArrayAdd c, a : ArrayAdd c, b : Print UBound(b); UBound(c(1))"), " 999999 999999\n");
    EXPECT_TRUE(runInLittleMemory("Dim a() As Integer, b() As Integer\nReDim a(999999) : b = a : Print \"shared\"\nb(0) = 1").starts_with("shared\nerror 9: "));
}

// ---------------------------------------------------------------------------
// Results
// ---------------------------------------------------------------------------

TEST(ScriptContainerTests, Results) {
    EXPECT_EQ(run("Function Files() As String()\nDim r() As String = {\"a\", \"b\"}\nReturn r\nEnd Function\nDim f() As String = Files() : f(0) = \"c\"\nPrint Join(f, \",\"); Files()(1); UBound(Files()); Join(Files(), \"-\")"), "c,bb 1a-b\n");
    EXPECT_EQ(run("Function Count(words() As String) As Integer(String)\nDim r(String) As Integer\nFor i As Integer = 0 To UBound(words) : r(words(i)) += 1 : Next\nReturn r\nEnd Function\nDim w() As String : Split(\"a b a\", \" \", w)\nPrint Count(w)(\"a\"); Count(w)(\"b\"); ArrayLen(Count(w))"), " 2 1 2\n");
    EXPECT_EQ(run("Type Item\ntags As String()\nEnd Type\nFunction Make(tag As String) As Item\nDim i As Item : ArrayAdd i.tags, tag : Return i\nEnd Function\nFunction All() As Item(String)\nDim r As Item(String) : r(\"x\") = Make(\"one\") : Return r\nEnd Function\nPrint All()(\"x\").tags(0); Make(\"two\").tags(0)"), "onetwo\n");
    EXPECT_EQ(run("Function Nothing() As Integer()\nEnd Function\nPrint UBound(Nothing()) : Print Nothing()(0)"), "-1\nerror 3: Index 0 in an empty array\n");
    EXPECT_EQ(run("Function Upto(n As Integer) As Integer()\nDim r() As Integer\nIf n > 0 Then r = Upto(n - 1)\nArrayAdd r, n\nReturn r\nEnd Function\nDim a As Integer() = Upto(200) : Print UBound(a); a(0); a(200)"), " 200 0 200\n");
}

TEST(ScriptContainerTests, ResultsOfOtherVariables) {
    // Only what ends with the function is moved.
    EXPECT_EQ(run("Dim Shared cache() As Integer\nFunction Cached() As Integer()\nIf UBound(cache) < 0 Then ArrayAdd cache, 1\nReturn cache\nEnd Function\nDim a() As Integer = Cached() : a(0) = 5 : Print a(0); cache(0); Cached()(0)"), " 5 1 1\n");
    EXPECT_EQ(run("Function Same(list() As Integer) As Integer()\nlist(0) += 1\nReturn list\nEnd Function\nDim a() As Integer = {1, 2}, b As Integer() = Same(a) : b(1) = 8\nPrint a(0); a(1); b(0); b(1); Same(Same(a))(0)"), " 2 2 2 8 4\n");
    EXPECT_EQ(run("Function F() As Integer()\nDim a() As Integer = {1}\nFunction = a\na(0) = 50\nEnd Function\nFunction G(ByVal s As String) As String\ns &= \"!\" : Return s\nEnd Function\nDim t As String = \"t\" : Print F()(0); G(t); t"), " 1t!t\n");
    EXPECT_EQ(run("Function F() As Integer()\nOn Error Goto Failed\nDim a() As Integer = {1}\na(5) = 1\nReturn a\nFailed: ArrayAdd a, 2 : Return a\nEnd Function\nPrint UBound(F()); F()(1)"), " 1 2\n");
}

/// A result is moved to the caller, who can then change it without a copy.
TEST(ScriptContainerTests, ResultsArentCopied) {
    EXPECT_EQ(runInLittleMemory("Dim a() As Integer = Make(1000000) : a(1) = 2 : Print a(0); a(1); UBound(a)"), " 1 2 999999\n");
    EXPECT_EQ(runInLittleMemory("Function Outer() As Integer()\nDim a() As Integer = Make(1000000)\na(1) = 2\nReturn a\nEnd Function\nDim d(String) As Integer()\nd(\"x\") = Outer() : d(\"x\")(2) = 3 : Print d(\"x\")(0); d(\"x\")(1); d(\"x\")(2)"), " 1 2 3\n");
    EXPECT_EQ(runInLittleMemory("Function Half() As Integer()\nDim a() As Integer = Make(1000000)\nFunction = a\nEnd Function\nDim a As Integer() = Half() : a(1) = 2 : Print a(0); a(1)"), " 1 2\n");
    EXPECT_EQ(runInLittleMemory("Type T\nlist() As Integer\nEnd Type\nFunction Boxed() As T\nDim t As T : t.list = Make(1000000) : t.list(1) = 2\nReturn t\nEnd Function\nDim b As T = Boxed() : b.list(2) = 3 : Print b.list(0); b.list(1); b.list(2)"), " 1 2 3\n");
}

TEST(ScriptContainerTests, ResultsForAnOwner) {
    EXPECT_EQ(check("Function F() As Integer()\nReturn 5\nEnd Function"), "2,8: The result of 'F' has to be Integer(), not Integer\n");
    EXPECT_EQ(check("Function F() As Integer()\nEnd Function\nF()(0) = 5"), "3,1: 'F' isn't a variable and can't be changed\n");
    EXPECT_EQ(check("Function F() As Integer(String)\nEnd Function\nPrint F(\"x\")"), "3,7: 'F' needs 0 arguments, found 1\n3,7: 'F' is a dictionary and needs an index here\n");
}

// ---------------------------------------------------------------------------
// The host
// ---------------------------------------------------------------------------

namespace {

enum class Color : std::uint8_t {
    Red,
    Green,
};

} // namespace

TEST(ScriptContainerTests, TypesOfTheHost) {
    std::map<std::int64_t, std::vector<std::string>> seen;
    std::vector<std::vector<double>> table;
    const auto environment = makeEnvironment([&](Environment& env) {
        env.enumeration<Color>("Color", { { "Red", Color::Red }, { "Green", Color::Green } });
        env.function("Rows", { "count" }, [](const std::int64_t count) { return std::vector(static_cast<std::size_t>(count), std::vector<double> { 1, 2 }); });
        env.function("Names", {}, []() { return std::map<Color, std::string> { { Color::Red, "red" }, { Color::Green, "green" } }; });
        env.function("Primes", {}, []() -> std::expected<std::vector<std::int64_t>, std::string> { return std::vector<std::int64_t> { 2, 3, 5 }; });
        env.function("Show", { "map" }, [&](const std::map<std::int64_t, std::vector<std::string>>& map) { seen = map; });
        env.function("Extend", { "flags" }, [](std::map<bool, std::int64_t>& flags) { flags[true]++; });
        env.variable("Table", [&] { return table; }, [&](std::vector<std::vector<double>> value) { table = std::move(value); });
    });
    EXPECT_EQ(run("Print Rows(3)(2)(1); UBound(Rows(2)); Names()(Color.Green); Names()(0); Primes()(2) : Dim n(Color) As String = Names() : Print ArrayLen(n)", environment), " 2 1greenred 5\n 2\n");
    EXPECT_EQ(run("Dim m(Integer) As String() : ArrayAdd m(7), \"a\" : ArrayAdd m(7), \"b\" : Show m\nDim f(Boolean) As Integer : Extend f : Extend f : Print f(True)", environment), " 2\n");
    EXPECT_EQ(seen, (std::map<std::int64_t, std::vector<std::string>> { { 7, { "a", "b" } } }));
    EXPECT_EQ(run("Dim t As Double()() = Rows(1) : t(0)(1) = 0.5 : Table = t : Print Table(0)(1); UBound(Table)", environment), " 0.5 0\n");
    EXPECT_EQ(table, (std::vector<std::vector<double>> { { 1, 0.5 } }));
    EXPECT_EQ(check("Dim m(String) As String() : Show m", environment), "1,34: Argument 'map' of 'Show' has to be String(Integer)(), not String(String)()\n");
}

TEST(ScriptContainerTests, ResultsForTheHost) {
    using Groups = std::map<std::string, std::vector<std::int64_t>>;
    std::optional<ScriptProcedure<Groups(const std::vector<std::vector<std::int64_t>>&)>> group;
    const auto environment = makeEnvironment([&](Environment& env) { group = env.procedure<Groups(const std::vector<std::vector<std::int64_t>>&)>("Group", { "rows" }); });
    const auto script = Script::compile({ .text = "Function Group(rows As Integer()()) As Integer(String)()\nDim r(String) As Integer()\nr(\"last\") = rows(UBound(rows)) : ArrayAdd r(\"last\"), 9\nReturn r\nEnd Function", .origin = "test" }, environment);
    ASSERT_TRUE(script.has_value()) << describeErrors(script.error());
    auto instance = script->start({});
    EXPECT_FALSE(instance.run().error);
    const auto result = (*group)(instance, { { 1 }, { 2, 3 } });
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, (Groups { { "last", { 2, 3, 9 } } }));
}

TEST(ScriptContainerTests, SavedScripts) {
    constexpr std::string_view source = "Type T\nm(Double) As String()\nEnd Type\nFunction F() As T(Boolean)\nDim r As T(Boolean) : ArrayAdd r(True).m(0.5), \"x\" : Return r\nEnd Function\nPrint F()(True).m(0.5)(0)";
    const auto original = Script::compile({ .text = source, .origin = "test" }, makeEnvironment());
    ASSERT_TRUE(original.has_value());
    const auto loaded = Script::load(original->save(), { .text = source, .origin = "test" }, makeEnvironment());
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->save(), original->save());
    std::string output;
    EXPECT_FALSE(loaded->run({ .print = [&](const std::string_view text) { output += text; } }).error);
    EXPECT_EQ(output, "x\n");
}

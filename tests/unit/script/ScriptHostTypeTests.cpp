//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ScriptTestSupport.hpp"

namespace {

enum class Mode : std::uint8_t {
    Debug,
    Release,
};

struct Compiler {
    std::string path;
    std::vector<std::string> flags;
};

struct File {
    std::string path;
    std::int64_t size = -1;
    bool isOpen = false;
    double ratio = 0.5;
    Mode mode = Mode::Debug;
    Compiler compiler {};
    std::map<std::string, std::int64_t> marks {};
    int hidden = 0; ///< Scripts don't see it.
};

} // namespace

template<>
struct fbide::script::HostRecord<Compiler> {
    static constexpr auto kName = "Project.Compiler";
    static constexpr std::tuple kFields { HostField { "path", &Compiler::path }, HostField { "flags", &Compiler::flags } };
};

template<>
struct fbide::script::HostRecord<File> {
    static constexpr auto kName = "Project.File";
    static constexpr std::tuple kFields {
        HostField { "path", &File::path },
        HostField { "size", &File::size },
        HostField { "isOpen", &File::isOpen },
        HostField { "ratio", &File::ratio },
        HostField { "mode", &File::mode },
        HostField { "compiler", &File::compiler },
        HostField { "marks", &File::marks },
    };
};

using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// What scripts have given to the host.
struct Host {
    std::vector<File> files { { .path = "main.bas", .size = 10 }, { .path = "util.bas", .size = 20 } };
    std::vector<File> added;
    std::optional<Mode> mode;
};

auto makeHost(Host& host) -> std::shared_ptr<const Environment> {
    return makeEnvironment([&](Environment& env) {
        env.enumeration<Mode>("Build.Mode", { { "Debug", Mode::Debug }, { "Release", Mode::Release } });
        env.variable("Project.Files", [&] { return host.files; });
        env.variable("Project.Main", [&] { return host.files.front(); }, [&](File file) { host.files.front() = std::move(file); });
        env.function("Add", { "file" }, [&](const File& file) { host.added.push_back(file); });
        env.function("AddAll", { "files" }, [&](const std::vector<File>& files) { host.added = files; });
        env.function("Rename", { "file", "path" }, [](File& file, const std::string& path) { file.path = path; });
        env.function("Find", { "path" }, [&](const std::string& path) -> std::expected<File, std::string> {
            const auto it = std::ranges::find(host.files, path, &File::path);
            if (it == host.files.end()) {
                return std::unexpected("There is no file '" + path + "'");
            }
            return *it;
        });
        env.function("Start", { "mode" }, [&](const Mode mode) { host.mode = mode; });
        env.function("GetMarks", { "marks" }, [](std::map<std::string, std::int64_t>& marks) { const auto count = marks.size();
            marks["host"] = static_cast<std::int64_t>(count); });
    });
}

auto runWith(Host& host, const std::string_view source) -> std::string {
    return run(source, makeHost(host));
}

} // namespace

TEST(ScriptHostTypeTests, ArrayOfRecords) {
    Host host;
    EXPECT_EQ(runWith(host, "Print Project.Files(0).path; Project.Files(1).size; UBound(Project.Files)"), "main.bas 20 1\n");
    EXPECT_EQ(runWith(host, "For i As Integer = 0 To UBound(Project.Files)\nDim f As Project.File = Project.Files(i)\nPrint f.path; f.isOpen; f.ratio; f.mode;\nNext"), "main.basfalse 0.5 0util.basfalse 0.5 0");
    EXPECT_EQ(runWith(host, "Print Project.Files(2).path"), "error 1: Index 2 is outside of the bounds 0 To 1\n");
}

TEST(ScriptHostTypeTests, RecordsForTheHost) {
    Host host;
    EXPECT_EQ(runWith(host, "Dim f As Project.File : f.path = \"a.bas\" : f.size = 7 : f.mode = Build.Mode.Release\nArrayAdd(f.compiler.flags(), \"-g\") : f.marks(\"x\") = 3 : f.compiler.path = \"fbc\"\nAdd(f)"), "");
    ASSERT_EQ(host.added.size(), 1);
    const auto& file = host.added.front();
    EXPECT_EQ(file.path, "a.bas");
    EXPECT_EQ(file.size, 7);
    EXPECT_EQ(file.mode, Mode::Release);
    EXPECT_EQ(file.compiler.path, "fbc");
    EXPECT_EQ(file.compiler.flags, std::vector<std::string> { "-g" });
    EXPECT_EQ(file.marks.at("x"), 3);
    EXPECT_EQ(file.hidden, 0);

    EXPECT_EQ(runWith(host, "Dim list(1) As Project.File : list(1).path = \"b\" : AddAll(list())"), "");
    ASSERT_EQ(host.added.size(), 2);
    EXPECT_EQ(host.added[1].path, "b");
    EXPECT_EQ(host.added[1].size, 0); // Records of scripts start with zeros.
}

TEST(ScriptHostTypeTests, RecordsInBothDirections) {
    Host host;
    EXPECT_EQ(runWith(host, "Dim f As Project.File = Find(\"util.bas\") : Rename(f, \"new.bas\") : Print f.path; f.size; Find(\"main.bas\").size"), "new.bas 20 10\n");
    EXPECT_EQ(runWith(host, "Print Find(\"none\").path"), "error 1: There is no file 'none'\n");
    EXPECT_EQ(runWith(host, "Dim f As Project.File = Project.Main : f.size = 99 : Project.Main = f : Print Project.Files(0).size"), " 99\n");
    EXPECT_EQ(host.files.front().size, 99);
    EXPECT_EQ(runWith(host, "Dim m(String) As Integer : m(\"a\") = 1 : m(\"b\") = 2 : GetMarks(m()) : Print m(\"host\"); m(\"a\")"), " 2 1\n");
}

TEST(ScriptHostTypeTests, RecordsLikeThoseOfTheScript) {
    Host host;
    EXPECT_EQ(runWith(host, "Type Entry\nfile As Project.File\ncompilers(String) As Project.Compiler\nEnd Type\nDim e As Entry\ne.file = Project.Files(1) : e.compilers(\"x\").path = \"fbc\"\nPrint e.file.path; e.compilers(\"x\").path"), "util.basfbc\n");
    EXPECT_EQ(runWith(host, "Function Newest(files() As Project.File) As Project.File\nReturn files(UBound(files))\nEnd Function\nDim list() As Project.File\nArrayAdd(list(), Project.Main)\nPrint Newest(list()).path"), "main.bas\n");
    EXPECT_EQ(runWith(host, "Using Project\nDim f As File, c As Compiler\nf.compiler = c : f.path = \"u\" : Print f.path"), "u\n");
}

TEST(ScriptHostTypeTests, WrongUse) {
    Host host;
    const auto environment = makeHost(host);
    EXPECT_EQ(check("Print Project.Files(0).name", environment), "1,24: Project.File has no field 'name'\n");
    EXPECT_EQ(check("Dim f As Project.File\nf.size = \"x\"", environment), "2,10: The value of 'size' has to be Integer, not String\n");
    EXPECT_EQ(check("Dim f As Project.Folder", environment), "1,10: Unknown type 'Project.Folder'\n");
    EXPECT_EQ(check("Type T\nn As Integer\nEnd Type\nDim x As T\nAdd(x)", environment), "5,5: Argument 'file' of 'Add' has to be Project.File, not T\n");
}

TEST(ScriptHostTypeTests, Enumerations) {
    Host host;
    EXPECT_EQ(runWith(host, "Dim m As Build.Mode = Build.Mode.Release\nStart(m)\nPrint m; Build.Mode.Debug"), " 1 0\n");
    EXPECT_EQ(host.mode, Mode::Release);
    EXPECT_EQ(runWith(host, "Select Case Project.Files(0).mode\nCase Build.Mode.Release : Print \"release\"\nCase Build.Mode.Debug : Print \"debug\"\nEnd Select"), "debug\n");
    EXPECT_EQ(check("Print Build.Mode.Fast", makeHost(host)), "1,18: Unknown name 'Fast' in 'Build.Mode'\n");
}

TEST(ScriptHostTypeTests, FunctionsForAnyType) {
    std::string seen;
    const auto environment = makeEnvironment([&](Environment& env) {
        env.function("Show", { "value" }, [&](const Value& value) { seen += value.type().name() + ";"; });
        env.function("First", { "list", "value" }, [](Array& list, const Value& value) { list.items.front() = value; });
        env.function("Both", { "a", "b" }, [](const Value& /* a */, const Value& /* b */) {});
    });
    EXPECT_EQ(run("Dim t As String, d(String) As Integer, a() As Double\nShow(t) : Show(5) : Show(0.5) : Show(True)", environment), "");
    EXPECT_EQ(seen, "String;Integer;Double;Boolean;");
    EXPECT_EQ(run("Dim a(1) As Integer, b() As Integer\nArrayCopy(a(), b())\nFirst(a(), 5) : Print a(0); b(0)", environment), " 5 0\n"); // Copies are independent.
    EXPECT_EQ(check("Both(1, \"x\")", environment), "1,9: Argument 'b' of 'Both' has to be Integer, not String\n");
}

TEST(ScriptHostTypeTests, SavedScripts) {
    Host host;
    constexpr std::string_view source = "Dim f As Project.File = Project.Files(0), all(String) As Project.File\nall(\"x\") = f : all(\"y\").compiler.path = \"c\"\nPrint all(\"x\").path; all(\"y\").compiler.path";
    const auto original = Script::compile({ .text = source, .origin = "test" }, makeHost(host));
    ASSERT_TRUE(original.has_value());
    const auto loaded = Script::load(original->save(), { .text = source, .origin = "test" }, makeHost(host));
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->save(), original->save());
    std::string output;
    EXPECT_FALSE(loaded->run({ .print = [&](const std::string_view text) { output += text; } }).error);
    EXPECT_EQ(output, "main.basc\n");
}

namespace {

// Two versions of a host's record.
struct OldRecord {
    std::int64_t a = 0;
};
struct NewRecord {
    double a = 0;
};

} // namespace

template<>
struct fbide::script::HostRecord<OldRecord> {
    static constexpr auto kName = "R";
    static constexpr std::tuple kFields { HostField { "a", &OldRecord::a } };
};
template<>
struct fbide::script::HostRecord<NewRecord> {
    static constexpr auto kName = "R";
    static constexpr std::tuple kFields { HostField { "a", &NewRecord::a } };
};

TEST(ScriptHostTypeTests, SavedScriptWithAnotherField) {
    constexpr std::string_view source = "Dim r As R : r.a = 1 : Print r.a";
    const auto before = makeEnvironment([](Environment& env) { env.record<OldRecord>(); });
    const auto after = makeEnvironment([](Environment& env) { env.record<NewRecord>(); });
    const auto script = Script::compile({ .text = source, .origin = "test" }, before);
    ASSERT_TRUE(script.has_value());
    EXPECT_TRUE(Script::load(script->save(), { .text = source, .origin = "test" }, before).has_value());
    const auto loaded = Script::load(script->save(), { .text = source, .origin = "test" }, after);
    ASSERT_FALSE(loaded.has_value());
    EXPECT_EQ(loaded.error(), LoadError::OtherEnvironment);
}

TEST(ScriptHostTypeTests, RefusesWrongTypes) {
    Environment env;
    env.record<OldRecord>();
    EXPECT_NO_THROW(env.record<OldRecord>());
    EXPECT_THROW(env.record<NewRecord>(), std::invalid_argument); // The same name.
    EXPECT_NO_THROW(env.variable("R", [] { return OldRecord {}; }));
    env.constant("Taken", 1);
    EXPECT_THROW(env.enumeration<Mode>("Taken", { { "Debug", Mode::Debug } }), std::invalid_argument);
}

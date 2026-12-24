//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildPlan.hpp"
#include <limits>
#include "BuildTask.hpp"
#include "CompileCommand.hpp"
#include "CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "document/DocumentPath.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {

// The time now, as the file system has it for files in `folder`. That can differ from the
// clock of the system, and has a coarser unit. A file that is written later never has an
// earlier time, but may have the same. Without an answer, no file is older.
auto startTime(const fs::path& folder) -> std::int64_t {
    const auto marker = folder / "started";
    std::ofstream(marker, std::ios::binary) << "1";
    const auto state = FileState::of(marker);
    return state ? state.time : std::numeric_limits<std::int64_t>::min();
}

// Describe `file` as it is now. The hash first: what is written after that has a later time.
void readFile(RecordedFile& file, const std::int64_t started) {
    file.hash = hashFile(file.path);
    file.state = FileState::of(file.path);
    if (file.state.time >= started) {
        file.state = {}; // could change again within the same unit of time
    }
}

// The index of the file `path` in `record`, where it is added if necessary.
auto indexOf(const fs::path& path, BuildPlan& plan, BuildRecord& record) -> std::size_t {
    const auto [it, isNew] = plan.fileIndex.try_emplace(spellingKey(path), record.files.size());
    if (isNew) {
        record.files.push_back({ .path = path });
    }
    return it->second;
}

// Whether `file` had the content that `record` describes from the start of the build until now.
auto isUnchanged(RecordedFile& file, const std::int64_t started) -> bool {
    if (file.hash != 0) {
        const auto state = FileState::of(file.path);
        return state && (state == file.state || hashFile(file.path) == file.hash);
    }
    // Nobody knew that it would be included. So only its time can tell.
    readFile(file, started);
    if (file.state) {
        return true;
    }
    file.hash = 0;
    return false;
}

// The files among `arguments`: neither an option nor the value of one.
auto isFile(const std::vector<wxString>& arguments, const std::size_t index) -> bool {
    return !arguments[index].StartsWith("-") && (index == 0 || !takesValue(arguments[index - 1]));
}

// What fbc links besides objects: files, and the folders where it searches for libraries.
auto findLibraries(const wxString& compileTemplate, const std::vector<wxString>& arguments) -> std::vector<wxString> {
    auto tokens = CompileCommand::tokenizeTemplate(compileTemplate);
    if (const auto file = std::ranges::find(tokens, wxString("<$file>")); file != tokens.end()) {
        tokens.insert(tokens.erase(file), arguments.begin(), arguments.end());
    }
    if (const auto fbc = std::ranges::find(tokens, wxString("<$fbc>")); fbc != tokens.end()) {
        tokens.erase(tokens.begin(), std::next(fbc));
    }
    std::vector<wxString> found { "." }; // fbc searches the folder that it runs in, too
    for (std::size_t index = 0; index < tokens.size(); index++) {
        if (isFile(tokens, index) || (index > 0 && tokens[index - 1] == "-p")) {
            found.push_back(tokens[index]);
        }
    }
    return found;
}

// A number that stands for the state of the file `path`, or of all libraries in the folder
// `path`. 0 when one of them could change without that showing. Files in `ignored`, given by
// their `spellingKey`, don't count.
auto describeLibraries(const fs::path& path, const std::array<wxString, 2>& ignored, const std::int64_t started) -> std::uint64_t {
    std::vector<std::string> files;
    bool certain = true;
    const auto add = [&](const fs::path& file, const FileState& state) {
        certain = certain && state.time < started;
        files.push_back(std::to_string(state.time) + " " + std::to_string(state.size) + " " + toUtf8(file.filename()) + "\n");
    };
    if (const auto state = FileState::of(path)) {
        add(path, state);
    } else {
        std::error_code ec;
        for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
            static constexpr std::array extensions { ".a", ".lib", ".dll", ".so", ".dylib" };
            const auto extension = toWxString(it->path().extension());
            const bool isLibrary = std::ranges::any_of(extensions, [&](const char* other) { return extension.IsSameAs(other, false); });
            if (isLibrary && std::ranges::find(ignored, spellingKey(it->path())) == ignored.end()) {
                add(it->path(), FileState::of(*it));
            }
        }
        std::ranges::sort(files); // not every file system has an order
    }
    auto hash = hashBytes({});
    for (const auto& file : files) {
        hash = hashBytes(file, hash);
    }
    return certain ? hash : 0;
}

auto describeLibraries(const wxString& name, const LinkStep& link, const BuildPlan& plan) -> std::uint64_t {
    const auto path = (plan.directory / toFsPath(name)).lexically_normal();
    return describeLibraries(path, { spellingKey(link.output), spellingKey(link.importLibrary) }, plan.started);
}

// Why the output has to be linked although no module is compiled.
auto findLinkReason(const LinkStep& link, const std::optional<RecordedOutput>& last) -> std::optional<BuildReason> {
    if (!last) {
        return BuildReason { "unknown" };
    }
    if (hashBytes(link.command.utf8_string()) != last->command) {
        return BuildReason { "command" };
    }
    if (const auto state = FileState::of(link.output); !state || state != last->file || FileState::of(link.importLibrary) != last->importLibrary) {
        return BuildReason { "output" };
    }
    for (const auto& [name, value] : link.libraries) {
        if (const auto it = last->libraries.find(name); value == 0 || it == last->libraries.end() || it->second != value) {
            return BuildReason { "library", name };
        }
    }
    return std::nullopt;
}

} // namespace

auto fbide::planBuild(
    const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main,
    const BuildTarget& target, const ConfigManager& config, BuildRecord& record
) -> BuildPlan {
    if (const auto it = std::ranges::find(modules, main); it != modules.end()) {
        std::rotate(modules.begin(), it, std::next(it)); // the order of the objects is that of one call
    }
    const auto& compiler = project.getCompilerConfig(nullptr);
    const auto type = project.getBuildSettings().type;
    const auto objects = project.getBuildFolder() / "obj";
    createStateFolder(objects);

    BuildPlan plan;
    plan.directory = project.getRoot()->path;
    plan.started = startTime(project.getBuildFolder());
    const auto makeCommand = [&](std::vector<wxString> arguments) {
        const auto command = CompileCommand::makeProject(std::move(arguments));
        if (plan.unreadable.empty()) {
            plan.unreadable = command.findUnreadable();
        }
        return command.build(compiler, config);
    };

    // What happened to each file since it was recorded: null, or the key of a reason.
    std::vector<const char*> changes;
    for (auto& file : record.files) {
        plan.fileIndex.emplace(spellingKey(file.path), changes.size());
        const auto state = FileState::of(file.path);
        const char* change = nullptr;
        if (!state || state != file.state) {
            const auto hash = file.hash;
            readFile(file, plan.started);
            if (!state) {
                change = "missing";
            } else if (file.hash == 0 || file.hash != hash) {
                change = "changed";
            }
        }
        changes.push_back(change);
    }

    const auto compilerState = FileState::of(config.getAppDir() / compiler.path);
    const bool sameCompiler = compilerState && compilerState == record.compiler;
    record.compiler = compilerState;

    // Linking gets these arguments, too, and in addition files such as libraries.
    auto options = makeArguments(project.getBuildLayer(target), target.platform);
    for (auto index = options.size(); index-- > 0;) {
        if (isFile(options, index)) {
            options.erase(options.begin() + static_cast<std::ptrdiff_t>(index));
        }
    }

    auto linkArguments = makeOutputArguments(project, target);
    const auto libraries = findLibraries(compiler.compileCommand, linkArguments);
    const auto last = std::exchange(record.modules, {}); // those that are no module any more go
    for (const auto* module : modules) {
        CompileStep step { .module = module->id, .source = module->path };
        // The id tells files with the same name apart. The name is for who reads messages of the linker.
        step.object = objects / toFsPath(toWxString(module->path.stem()) + "-" + module->id.string() + ".o");
        const auto object = makePathArgument(step.object, plan.directory);
        linkArguments.push_back(object);

        std::vector<wxString> arguments { "-c" };
        if (module == main && type == BuildSettings::OutputType::Executable) {
            // Not for a dynamic library: its code outside of procedures would never run.
            arguments.insert(arguments.end(), { "-m", toWxString(module->path.stem()) });
        }
        arguments.insert(arguments.end(), options.begin(), options.end());
        arguments.insert(arguments.end(), { "-showincludes", "-o", object, makePathArgument(module->path, plan.directory) });
        step.command = makeCommand(std::move(arguments));

        const auto it = last.find(module->id);
        const auto reason = [&] -> std::optional<BuildReason> {
            if (it == last.end()) {
                return BuildReason { "unknown" };
            }
            if (!sameCompiler) {
                return BuildReason { "compiler" };
            }
            if (hashBytes(step.command.utf8_string()) != it->second.command) {
                return BuildReason { "command" };
            }
            if (const auto state = FileState::of(step.object); !state || state != it->second.object) {
                return BuildReason { "object" };
            }
            for (const auto index : it->second.files) {
                if (changes[index] != nullptr) {
                    return BuildReason { changes[index], wxString::FromUTF8(shortName(record.files[index].path, plan.directory)) };
                }
            }
            return std::nullopt;
        }();
        if (!reason) {
            record.modules.insert(*it);
            continue;
        }
        step.reason = *reason;
        if (auto& source = record.files[indexOf(module->path, plan, record)]; source.hash == 0) {
            readFile(source, plan.started);
        }
        plan.compile.push_back(std::move(step));
    }

    LinkStep link { .output = project.getOutputPath(target), .command = makeCommand(std::move(linkArguments)) };
    if (type == BuildSettings::OutputType::DynamicLibrary && target.platform == BuildPlatform::Windows) {
        link.importLibrary = link.output.parent_path() / toFsPath("lib" + toWxString(link.output.stem()) + ".dll.a");
    }
    for (const auto& name : libraries) {
        link.libraries.emplace(name, describeLibraries(name, link, plan));
    }
    auto reason = findLinkReason(link, record.output);
    if (!plan.compile.empty()) {
        reason = { "compiled", wxString::FromUTF8(shortName(plan.compile.front().source, plan.directory)) };
    }
    if (reason) {
        link.reason = *reason;
        record.output.reset();
        plan.link = std::move(link);
    }

    // Let the time of the file system go on, usually by 1 to 15 ms, before something is compiled.
    // Then a file that was saved just now is older than the build.
    for (int tries = 0; !plan.compile.empty() && tries < 10; tries++) {
        if (const auto time = startTime(project.getBuildFolder()); time > plan.started) {
            plan.started = time;
            break;
        }
        wxMilliSleep(1);
    }
    return plan;
}

auto fbide::finishCompile(
    BuildPlan& plan, const CompileStep& step, const std::vector<fs::path>& includes, BuildRecord& record
) -> bool {
    const auto object = FileState::of(step.object);
    if (!object || object.time < plan.started) {
        return false;
    }
    RecordedModule module { .command = hashBytes(step.command.utf8_string()), .object = object };
    bool certain = true;
    const auto add = [&](const fs::path& path) {
        module.files.push_back(indexOf(path, plan, record));
        certain = isUnchanged(record.files[module.files.back()], plan.started) && certain;
    };
    add(step.source);
    std::ranges::for_each(includes, add);
    if (certain) {
        record.modules.insert_or_assign(step.module, std::move(module));
    }
    return true;
}

auto fbide::finishLink(const BuildPlan& plan, BuildRecord& record) -> bool {
    const auto& link = *plan.link;
    const auto file = FileState::of(link.output);
    if (!file) {
        return false;
    }
    auto& output = record.output.emplace();
    output.command = hashBytes(link.command.utf8_string());
    output.file = file;
    output.importLibrary = FileState::of(link.importLibrary);
    output.libraries = link.libraries; // from before linking, so a change meanwhile is noticed
    return true;
}

auto fbide::lockBuildFolder(const fs::path& folder) -> std::unique_ptr<wxSingleInstanceChecker> {
    const wxLogNull quiet;
    const auto name = "fbide-build-" + std::to_string(hashBytes(pathKey(folder).utf8_string()));
    auto lock = std::make_unique<wxSingleInstanceChecker>(name);
    return lock->IsAnotherRunning() ? nullptr : std::move(lock);
}

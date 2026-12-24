//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildPlan.hpp"
#include <limits>
#include "CompileCommand.hpp"
#include "CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "document/DocumentPath.hpp"
#include "workspace/BuildFlags.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {

// What is in the build folder besides the record.
constexpr auto kObjectFolder = "obj";
constexpr auto kStartedFile = "started";

// The folder that fbc runs in, among those with libraries.
constexpr auto kRoot = ".";

// The time now, as the file system has it for files in `folder`. That can differ from the
// clock of the system, and has a coarser unit. A file that is written later never has an
// earlier time, but may have the same. Without an answer, no file is older.
auto startTime(const fs::path& folder) -> std::int64_t {
    const auto marker = folder / kStartedFile;
    std::ofstream(marker, std::ios::binary) << "1";
    const auto state = FileState::of(marker);
    return state ? state.time : std::numeric_limits<std::int64_t>::min();
}

// The state of `path` if it was written after `started`. Else the build hasn't made it, although it
// may be there: fbc can write to another place, for example with `-x` in a `#cmdline`.
auto findMade(const fs::path& path, const std::int64_t started) -> FileState {
    const auto state = FileState::of(path);
    return state && state.time >= started ? state : FileState {};
}

// Describe `file` as it is now. The hash first: what is written after that has a later time.
void readFile(RecordedFile& file, const std::int64_t started) {
    file.hash = hashFile(file.path);
    file.state = FileState::of(file.path);
    if (file.state.time >= started) {
        file.state = {}; // could change again within the same unit of time
    }
}

// The index of the file `path` in `record`, where it is added if necessary. Then nobody knew it so far.
auto indexOf(const fs::path& path, BuildPlan& plan, BuildRecord& record) -> std::size_t {
    const auto [it, isNew] = plan.fileIndex.try_emplace(spellingKey(path), record.files.size());
    if (isNew) {
        record.files.push_back({ .path = path });
        plan.fileStates.push_back(FileState::of(path));
    }
    return it->second;
}

// Whether `file` had the content that `record` describes from the start of the build until now.
// `planned` is its state when that content was read.
auto isUnchanged(RecordedFile& file, FileState& planned, const std::int64_t started) -> bool {
    if (file.hash != 0) {
        // The same content isn't enough, as there could have been another one meanwhile. It has to be
        // compared when the time doesn't say enough: right after a save, or when it is in the future.
        const auto state = FileState::of(file.path);
        return state && state == planned && (state == file.state || hashFile(file.path) == file.hash);
    }
    // Nobody knew that it would be included. So only its time can tell.
    readFile(file, started);
    if (file.state) {
        planned = file.state;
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
    std::vector<wxString> found { kRoot }; // fbc searches the folder that it runs in, too
    for (std::size_t index = 0; index < tokens.size(); index++) {
        if (isFile(tokens, index) || (index > 0 && tokens[index - 1] == "-p")) {
            found.push_back(tokens[index]);
        }
    }
    return found;
}

// A number that stands for the state of the file `path`, or of all libraries in the folder
// `path`. 0 when one of them could change without that showing. Files in `ignored`, given by
// their `spellingKey`, don't count in a folder.
auto describeLibraries(const fs::path& path, const std::unordered_set<wxString>& ignored, const std::int64_t started) -> std::uint64_t {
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
            if (isLibrary && !ignored.contains(spellingKey(it->path()))) {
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

// What the record has to tell a link step from another one.
auto hashLink(const LinkStep& link) -> std::uint64_t {
    return hashBytes((link.command + (link.after.empty() ? "" : "\n") + link.after).utf8_string());
}

// Why the output has to be linked although no module is compiled.
auto findLinkReason(const LinkStep& link, const std::optional<RecordedOutput>& last) -> std::optional<BuildReason> {
    if (!last || last->command == 0) {
        return BuildReason { "unknown" };
    }
    if (hashLink(link) != last->command) {
        return BuildReason { "command" };
    }
    if (const auto state = FileState::of(link.output); !state || state != last->file || FileState::of(link.importLibrary) != last->importLibrary) {
        return BuildReason { "output" };
    }
    for (const auto& [name, value] : link.libraries) {
        if (const auto it = last->libraries.find(name); value == 0 || it == last->libraries.end() || it->second != value) {
            return name == kRoot ? BuildReason { "libraryInRoot" } : BuildReason { "library", name };
        }
    }
    return std::nullopt;
}

// The options for compiling a module: the flags, without files such as libraries.
auto compileOptions(const Project& project, const FbcSystem& system) -> std::vector<wxString> {
    auto options = makeArguments(project.getTargetSettings(system), system.family);
    for (auto index = options.size(); index-- > 0;) {
        if (isFile(options, index)) {
            options.erase(options.begin() + static_cast<std::ptrdiff_t>(index));
        }
    }
    return options;
}

// The arguments for compiling `module` with these `options` to `object`.
auto compileArguments(
    const Project& project, const std::vector<wxString>& options, const Project::Node& module, const Project::Node* main, const wxString& object
) -> std::vector<wxString> {
    std::vector<wxString> arguments { "-c" };
    if (&module == main && project.getOutputType() == BuildSettings::OutputType::Executable) {
        // Not for a dynamic library: its code outside of procedures would never run.
        arguments.insert(arguments.end(), { "-m", toWxString(module.path.stem()) });
    }
    arguments.insert(arguments.end(), options.begin(), options.end());
    arguments.insert(arguments.end(), { "-o", object, makePathArgument(module.path, project.getRoot()->path) });
    return arguments;
}

} // namespace

auto fbide::describeBuild(
    const Project& project, std::vector<const Project::Node*> modules, const Project::Node* main,
    const FbcSystem& system, const ConfigManager& config, std::unordered_set<wxString> written
) -> BuildRequest {
    if (const auto it = std::ranges::find(modules, main); it != modules.end()) {
        std::rotate(modules.begin(), it, std::next(it)); // the order of the objects is that of one call
    }
    std::ranges::copy(findResources(project, system), std::back_inserter(modules));
    const auto& compiler = project.getCompilerConfig(nullptr);
    const auto& root = project.getRoot()->path;
    BuildRequest request {
        .directory = root,
        .buildFolder = project.getBuildFolder(),
        .compiler = config.getAppDir() / compiler.path,
        .steps = {},
        .link = {
            .output = project.getOutputPath(system),
            .importLibrary = project.getImportLibraryPath(system),
            .after = project.getTargetSettings(system).after,
        },
        .written = std::move(written),
    };
    const auto makeCommand = [&](std::vector<wxString> arguments) {
        const auto command = CompileCommand::makeProject(std::move(arguments));
        if (request.unreadable.empty()) {
            request.unreadable = command.findUnreadable();
        }
        return command.build(compiler, config);
    };

    const auto objects = request.buildFolder / kObjectFolder;
    const auto options = compileOptions(project, system);
    auto& link = request.link;
    link.objects.folder = (makePathArgument(objects, root) + wxFileName::GetPathSeparator()).utf8_string();
    auto linkArguments = makeOutputArguments(project, system);
    for (const auto& name : findLibraries(compiler.compileCommand, linkArguments)) {
        link.libraries.emplace(name, 0);
    }
    for (const auto& file : project.getUsedLibraries(system).linked) {
        link.libraries.emplace(makePathArgument(file, root), 0); // also those that are given by folder and name
    }
    for (const auto* module : modules) {
        CompileStep step { .module = module->id, .source = module->path, .isResource = Project::isResource(*module) };
        // The id tells files with the same name apart. The name is for who reads messages of the linker.
        step.object = objects / toFsPath(toWxString(module->path.stem()) + "-" + module->id.string() + ".o");
        const auto object = makePathArgument(step.object, root);
        linkArguments.push_back(object);
        link.objects.sources.emplace(toWxString(step.object.filename()), module->path);
        link.objects.sources.emplace(spellingKey(module->path), module->path);

        auto arguments = compileArguments(project, options, *module, main, object);
        if (!step.isResource) {
            arguments.insert(arguments.begin(), "-showincludes");
        }
        step.command = makeCommand(std::move(arguments));
        request.steps.push_back(std::move(step));
    }
    link.command = makeCommand(std::move(linkArguments));
    request.written.insert({ spellingKey(link.output), spellingKey(link.importLibrary) });
    return request;
}

auto fbide::planBuild(BuildRequest request, BuildRecord& record, const std::atomic_bool& isStopped) -> BuildPlan {
    createStateFolder(request.buildFolder / kObjectFolder);

    BuildPlan plan;
    plan.directory = std::move(request.directory);
    plan.started = startTime(request.buildFolder);

    // What happened to each file since it was recorded: null, or the key of a reason.
    std::vector<const char*> changes;
    for (auto& file : record.files) {
        if (isStopped) {
            return plan;
        }
        plan.fileIndex.emplace(spellingKey(file.path), changes.size());
        const auto state = FileState::of(file.path); // before its content is read
        plan.fileStates.push_back(state);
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

    const auto compilerState = FileState::of(request.compiler);
    const bool sameCompiler = compilerState && compilerState == record.compiler;
    record.compiler = compilerState;

    const auto last = std::exchange(record.modules, {}); // those that are no module any more go
    for (auto& step : request.steps) {
        if (isStopped) {
            return plan;
        }
        const auto it = last.find(step.module);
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
        if (step.isResource) {
            // fbc has the resource compiler write another file, and fails to rename that when there is
            // an object. Without a word: it only has the exit code 1.
            std::error_code ec;
            fs::remove(step.object, ec);
            fs::remove(fs::path(step.object) += ".obj", ec);
        }
        if (auto& source = record.files[indexOf(step.source, plan, record)]; source.hash == 0) {
            readFile(source, plan.started);
        }
        plan.compile.push_back(std::move(step));
    }

    // Let the time of the file system go on, usually by 1 to 15 ms. Then a file that was saved just now
    // is older than the build.
    const auto waitForNextTime = [&] {
        for (int tries = 0; tries < 10; tries++) {
            if (const auto time = startTime(request.buildFolder); time > plan.started) {
                plan.started = time;
                return;
            }
            wxMilliSleep(1);
        }
    };
    auto& link = request.link;
    for (auto& [name, state] : link.libraries) {
        const auto path = (plan.directory / toFsPath(name)).lexically_normal();
        state = describeLibraries(path, request.written, plan.started);
        if (state == 0) { // maybe saved just now, for example by the build of another project
            waitForNextTime();
            state = describeLibraries(path, request.written, plan.started);
        }
    }
    auto reason = findLinkReason(link, record.output);
    if (!plan.compile.empty()) {
        reason = { "compiled", wxString::FromUTF8(shortName(plan.compile.front().source, plan.directory)) };
    }
    if (reason) {
        link.reason = *reason;
        if (record.output) {
            record.output->command = 0; // out of date, but still what we have made
        }
        plan.link = std::move(link);
    }

    if (!plan.compile.empty()) {
        waitForNextTime();
    }
    return plan;
}

auto fbide::finishCompile(
    BuildPlan& plan, const CompileStep& step, const std::vector<fs::path>& includes, BuildRecord& record
) -> bool {
    const auto object = findMade(step.object, plan.started);
    if (!object) {
        return false;
    }
    RecordedModule module { .command = hashBytes(step.command.utf8_string()), .object = object };
    bool certain = true;
    const auto add = [&](const fs::path& path) {
        const auto index = indexOf(path, plan, record);
        module.files.push_back(index);
        certain = isUnchanged(record.files[index], plan.fileStates[index], plan.started) && certain;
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
    const auto file = findMade(link.output, plan.started);
    if (!file) {
        return false;
    }
    auto& output = record.output.emplace();
    output.command = hashLink(link);
    output.file = file;
    output.importLibrary = findMade(link.importLibrary, plan.started);
    output.libraries = link.libraries; // from before linking, so a change meanwhile is noticed
    return true;
}

auto fbide::startOneCall(const fs::path& folder) -> std::int64_t {
    createStateFolder(folder);
    return startTime(folder);
}

auto fbide::recordOutput(const CompileJob& job) -> bool {
    const auto file = findMade(toFsPath(job.output), job.started);
    if (!file) {
        return false;
    }
    const auto root = toFsPath(job.directory);
    const auto path = job.buildFolder / BuildRecord::kFileName;
    auto record = BuildRecord::load(path, root);
    record.output = RecordedOutput { .file = file, .importLibrary = findMade(job.importLibrary, job.started) };
    std::ignore = record.save(path, root); // else Clean leaves the output, nothing worse
    return true;
}

auto fbide::makeCheck(
    const Project& project, const Project::Node& module, const Project::Node* main, const FbcSystem& system
) -> CompileJob {
    const auto folder = project.getBuildFolder() / kObjectFolder;
    createStateFolder(folder);
    const auto& root = project.getRoot()->path;
    const auto object = makePathArgument(folder / "check.o", root); // no name of a module, as it has no id
    auto arguments = compileArguments(project, compileOptions(project, system), module, main, object);
    if (const auto* options = project.getSourceOptions(); options != nullptr && options->type) {
        // With `-dll` or `-lib` in the source, `-c` doesn't count and fbc would make the library.
        std::ranges::replace(arguments, wxString("-c"), wxString("-pp"));
    }
    return {
        .command = CompileCommand::makeProject(std::move(arguments)),
        .directory = toWxString(root),
        .file = project.getRelativePath(module),
    };
}

auto BuiltFiles::of(const Project& project, const FbcSystem& system) -> BuiltFiles {
    return {
        .root = project.getRoot()->path,
        .buildFolder = project.getBuildFolder(),
        .output = project.getOutputPath(system),
        .importLibrary = project.getImportLibraryPath(system),
    };
}

auto fbide::cleanBuild(const BuiltFiles& files) -> CleanResult {
    CleanResult result;
    const auto check = [&](const fs::path& path, const std::error_code& ec) {
        if (ec && result.failed.empty()) {
            result.failed = path;
        }
    };
    const auto remove = [&](const fs::path& path) {
        std::error_code ec;
        fs::remove(path, ec);
        check(path, ec);
    };
    const auto& folder = files.buildFolder;
    const auto made = BuildRecord::load(folder / BuildRecord::kFileName, files.root).output.value_or(RecordedOutput {});
    const std::array outputs {
        std::pair { files.output, made.file },
        std::pair { files.importLibrary, made.importLibrary },
    };
    for (const auto& [path, state] : outputs) {
        const auto now = FileState::of(path);
        if (now && now == state) {
            remove(path);
        } else if (now && result.kept.empty()) {
            result.kept = path;
        }
    }
    std::error_code ec;
    fs::remove_all(folder / kObjectFolder, ec);
    check(folder / kObjectFolder, ec);
    if (result.failed.empty()) {
        remove(folder / BuildRecord::kFileName);
        remove(folder / kStartedFile);
        fs::remove(folder, ec); // unless something else is in it
    }
    return result;
}

auto fbide::lockBuildFolder(const fs::path& folder) -> std::unique_ptr<wxSingleInstanceChecker> {
    const wxLogNull quiet;
    const auto name = "fbide-build-" + std::to_string(hashBytes(pathKey(folder).utf8_string()));
    auto lock = std::make_unique<wxSingleInstanceChecker>(name);
    return lock->IsAnotherRunning() ? nullptr : std::move(lock);
}

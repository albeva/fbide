//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <fstream>
#include "ScriptFolderTest.hpp"
#include "script/ArchiveLibrary.hpp"

namespace fs = std::filesystem;
using namespace fbide::script;
using namespace fbide::script::test;

namespace {

/// Contents of a file with LF line ends, as git can change them.
auto readFile(const fs::path& path) -> std::string {
    std::ifstream stream { path, std::ios::binary };
    std::string text { std::istreambuf_iterator<char> { stream }, {} };
    std::erase(text, '\r');
    return text;
}

/// Without the file library, so nothing in a file can touch the disk.
auto makeCoreEnvironment() -> std::shared_ptr<const Environment> {
    auto environment = std::make_shared<Environment>();
    addCoreLibrary(*environment);
    return environment;
}

/// Code block of a Markdown text.
struct CodeBlock {
    std::string language;
    std::string text;
    int line; ///< Of its first line.
};

auto readCodeBlocks(const std::string& markdown) -> std::vector<CodeBlock> {
    constexpr std::string_view kFence = "```";
    std::vector<CodeBlock> blocks;
    std::istringstream stream { markdown };
    std::string line;
    bool isInside = false;
    for (int number = 1; std::getline(stream, line); number++) {
        if (line.starts_with(kFence)) {
            isInside = !isInside;
            if (isInside) {
                blocks.push_back({ .language = line.substr(kFence.size()), .text = {}, .line = number + 1 });
            }
        } else if (isInside) {
            blocks.back().text += line + "\n";
        }
    }
    return blocks;
}

const fs::path kData { FBIDE_TEST_DATA_DIR };
const fs::path kGuide = kData / ".." / ".." / "docs" / "scripting.md";

} // namespace

class ScriptGuideTests : public ScriptFolderTest {
protected:
    /// What `fbide script` has.
    std::shared_ptr<const Environment> m_environment = makeEnvironment(&fbide::addArchiveLibrary);
};

/// Each `name.txt` has to print what is in `name.out`. For scripts in syntax
/// that FreeBASIC has as well, that file is the output of FreeBASIC 1.10.1.
TEST(ScriptSampleTests, SamplesPrintWhatIsExpected) {
    int count = 0;
    for (const auto& entry : fs::directory_iterator { kData / "script" }) {
        if (entry.path().extension() == ".txt") {
            EXPECT_EQ(run(readFile(entry.path()), makeCoreEnvironment()), readFile(fs::path { entry.path() }.replace_extension(".out"))) << entry.path().filename();
            count++;
        }
    }
    EXPECT_GE(count, 5);
}

/// Each example in the guide is correct. When a `text` block follows, it is what
/// the example prints. Each of these runs in an empty folder.
TEST_F(ScriptGuideTests, ExamplesInTheGuide) {
    const auto blocks = readCodeBlocks(readFile(kGuide));
    int count = 0;
    for (std::size_t index = 0; index < blocks.size(); index++) {
        const auto& block = blocks[index];
        if (block.language != "freebasic") {
            continue;
        }
        count++;
        const auto place = "docs/scripting.md, line " + std::to_string(block.line);
        EXPECT_EQ(check(block.text, m_environment), "") << place;
        if (index + 1 < blocks.size() && blocks[index + 1].language == "text") {
            const auto folder = m_folder / std::to_string(block.line);
            std::filesystem::create_directory(folder);
            EXPECT_EQ(runScript(block.text, m_environment, { .folder = folder }).output, blocks[index + 1].text) << place;
        }
    }
    EXPECT_GE(count, 12);
}

TEST_F(ScriptGuideTests, GuideHasEveryFunction) {
    const auto guide = readFile(kGuide);
    std::string lower = guide;
    std::ranges::transform(lower, lower.begin(), [](const char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch; });
    for (const auto& name : m_environment->names()) {
        EXPECT_TRUE(lower.contains("`" + name + "(") || lower.contains("`" + name + "`")) << name;
    }
}

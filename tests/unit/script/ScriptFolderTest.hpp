//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include <iterator>
#include <random>
#include <gtest/gtest.h>
#include "ScriptTestSupport.hpp"
#include "script/Paths.hpp"

namespace fbide::script::test {

/// Each test makes a new folder in the temporary folder, and works only inside
/// of it.
class ScriptFolderTest : public testing::Test {
protected:
    void SetUp() override {
        const auto folder = std::filesystem::canonical(std::filesystem::temp_directory_path()) / ("fbide-script-" + std::to_string(std::random_device {}()));
        ASSERT_TRUE(std::filesystem::create_directory(folder));
        m_folder = folder;
    }

    void TearDown() override {
        if (!m_folder.empty()) {
            std::error_code error;
            std::filesystem::remove_all(m_folder, error);
        }
    }

    /// Output of a script that starts in the folder.
    [[nodiscard]] auto run(const std::string_view source) const -> std::string {
        return runScript(source, makeEnvironment(), { .folder = m_folder }).output;
    }

    void write(const std::string_view name, const std::string_view text) const {
        const auto path = m_folder / toPath(name);
        std::filesystem::create_directories(path.parent_path());
        std::ofstream { path, std::ios::binary } << text;
    }

    [[nodiscard]] auto read(const std::string_view name) const -> std::string {
        std::ifstream stream { m_folder / toPath(name), std::ios::binary };
        return stream ? std::string { std::istreambuf_iterator<char> { stream }, {} } : "(missing)";
    }

    [[nodiscard]] auto exists(const std::string_view name) const -> bool { return std::filesystem::exists(std::filesystem::symlink_status(m_folder / toPath(name))); }

    /// Make a link to a folder, both inside the test's folder. False when the
    /// system doesn't allow it.
    [[nodiscard]] auto link(const std::string_view name, const std::string_view target) const -> bool {
        std::error_code error;
        std::filesystem::create_directory_symlink(m_folder / toPath(target), m_folder / toPath(name), error);
        return !error;
    }

    std::filesystem::path m_folder;
};

} // namespace fbide::script::test

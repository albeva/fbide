//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include <expected>

namespace fbide::script {

/**
 * A number or a date as text, with a mask of FreeBASIC's `Format`: `#,##0.00`,
 * `0.0%`, `yyyy-mm-dd hh:nn` and so on. Gives the reason when the mask can't be
 * used. An empty mask gives all digits.
 *
 * A date is a serial: days since 1899-12-30, with the time as a fraction. The
 * result doesn't depend on settings of the system.
 */
[[nodiscard]] auto formatNumber(double value, std::string_view mask) -> std::expected<std::string, std::string>;

/// Serial of a date with a time, which has to be in local time already.
[[nodiscard]] auto toDateSerial(const std::tm& time) -> double;

} // namespace fbide::script

//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/Format.hpp"
#include <chrono>
#include <cmath>
#include <ctime>
#include "script/Diagnostic.hpp"
#include "script/Token.hpp"
#include "script/Value.hpp"
using namespace fbide::script;

namespace {

using Result = std::expected<std::string, std::string>;

auto wrongMask(const std::string_view mask, const std::string_view reason) -> std::unexpected<std::string> {
    return std::unexpected("Can't use the mask " + quote(mask) + ": " + std::string { reason });
}

// ---------------------------------------------------------------------------
// Masks
// ---------------------------------------------------------------------------

/// A part of a mask. Text after a backslash or between quotes is literal.
struct Piece {
    std::string_view text;
    bool isLiteral;
};

auto splitMask(const std::string_view mask) -> std::vector<Piece> {
    std::vector<Piece> pieces;
    std::size_t start = 0;
    const auto addPlain = [&](const std::size_t end) {
        if (end > start) {
            pieces.push_back({ .text = mask.substr(start, end - start), .isLiteral = false });
        }
    };
    for (std::size_t index = 0; index < mask.size(); index++) {
        if (mask[index] != '\\' && mask[index] != '"') {
            continue;
        }
        addPlain(index);
        const auto end = mask[index] == '"' ? std::min(mask.find('"', index + 1), mask.size()) : std::min(index + 2, mask.size());
        pieces.push_back({ .text = mask.substr(index + 1, end - index - 1), .isLiteral = true });
        index = mask[index] == '"' ? end : end - 1;
        start = index + 1;
    }
    addPlain(mask.size());
    return pieces;
}

/// Length of `AM/PM` or `A/P`, in any case, at the start of a text. Otherwise 0.
auto lengthOfHalfDay(const std::string_view text) -> std::size_t {
    for (const std::string_view word : { "am/pm", "a/p" }) {
        if (toLower(text.substr(0, word.size())) == word) {
            return word.size();
        }
    }
    return 0;
}

enum class MaskKind : std::uint8_t { Text,
    Number,
    Date };

/// The first character that has a meaning decides.
auto kindOf(const std::vector<Piece>& pieces) -> MaskKind {
    for (const auto& piece : pieces) {
        for (std::size_t index = 0; index < piece.text.size() && !piece.isLiteral; index++) {
            const auto ch = piece.text[index];
            if (std::string_view { "0#.,%+-eE" }.contains(ch)) {
                return MaskKind::Number;
            }
            if (std::string_view { "dmMyhHnst/:" }.contains(ch) || lengthOfHalfDay(piece.text.substr(index)) > 0) {
                return MaskKind::Date;
            }
        }
    }
    return MaskKind::Text;
}

// ---------------------------------------------------------------------------
// Numbers
// ---------------------------------------------------------------------------

/// A number without its sign, as `0.<digits>` * 10 ^ `point`. The digits don't
/// end with zeros, and there are none for 0.
struct Decimal {
    std::string digits;
    std::int64_t point = 0;

    void trim() {
        digits.erase(digits.find_last_not_of('0') + 1);
        if (digits.empty()) {
            point = 0;
        }
    }

    /// Leave a number of decimals. As in FreeBASIC, a half goes towards zero,
    /// and so does what is up to 1e-15 above it. This makes 9.6 of 9.65 too,
    /// which in binary is a little more than that.
    void roundTo(const std::int64_t decimals) {
        const auto count = point + decimals;
        if (count >= std::ssize(digits)) {
            return;
        }
        const auto isUp = count >= 0 && isMoreThanHalf(std::string_view { digits }.substr(static_cast<std::size_t>(count)), decimals);
        digits.resize(static_cast<std::size_t>(std::max<std::int64_t>(count, 0)));
        if (isUp) {
            digits.erase(digits.find_last_not_of('9') + 1);
            if (digits.empty()) {
                digits = "1";
                point++;
            } else {
                digits.back()++;
            }
        }
        trim();
    }

    /// The digit for 10 ^ `place`.
    [[nodiscard]] auto at(const std::int64_t place) const -> char {
        const auto index = point - 1 - place;
        return index >= 0 && index < std::ssize(digits) ? digits[static_cast<std::size_t>(index)] : '0';
    }

private:
    /// Whether the digits after some decimals are more than a half of the last one.
    static auto isMoreThanHalf(const std::string_view rest, const std::int64_t decimals) -> bool {
        constexpr std::int64_t kTolerance = 15;
        if (rest.front() != '5') {
            return rest.front() > '5';
        }
        const auto next = rest.find_first_not_of('0', 1);
        return next != std::string_view::npos && static_cast<std::int64_t>(next) + decimals < kTolerance;
    }
};

/// All digits of a finite number, or `count` rounded ones.
auto toDecimal(const double number, const int count) -> Decimal {
    std::string text(static_cast<std::size_t>(count) + 32, '\0');
    text.resize(static_cast<std::size_t>(std::snprintf(text.data(), text.size(), "%.*e", count - 1, std::abs(number))));
    const auto exponent = text.find('e');
    Decimal decimal { .digits = {}, .point = std::strtol(text.c_str() + exponent + 1, nullptr, 10) + 1 };
    std::ranges::copy_if(text.substr(0, exponent), std::back_inserter(decimal.digits), [](const char ch) { return ch >= '0' && ch <= '9'; }); // The point depends on the locale.
    decimal.trim();
    return decimal;
}

/// A mask for a number, taken apart.
struct NumberMask {
    enum class Kind : std::uint8_t { Text,
        Whole,
        Fraction,
        Exponent,
        Point,
        ExponentStart,
        Minus,
        Plus };
    struct Part {
        Kind kind;
        std::string text; ///< For a digit, `0` or `#`.
    };
    std::vector<Part> parts {};
    std::int64_t scale = 0; ///< Number of digits that commas leave out.
    bool isPercent = false;
    bool hasSeparators = false;

    [[nodiscard]] auto count(const Kind kind) const -> std::int64_t { return std::ranges::count(parts, kind, &Part::kind); }
    [[nodiscard]] auto has(const Kind kind) const -> bool { return count(kind) > 0; }
};

auto parseNumberMask(const std::string_view mask, const std::vector<Piece>& pieces) -> std::expected<NumberMask, std::string> {
    using enum NumberMask::Kind;
    NumberMask result;
    auto digits = Whole;
    bool hasSign = false;
    const auto add = [&](const NumberMask::Kind kind, const std::string_view text) { result.parts.push_back({ .kind = kind, .text = std::string { text } }); };
    for (const auto& [text, isLiteral] : pieces) {
        if (isLiteral) {
            add(Text, text);
            continue;
        }
        for (std::size_t index = 0; index < text.size(); index++) {
            const auto one = text.substr(index, 1);
            const auto next = index + 1 < text.size() ? text[index + 1] : '\0';
            switch (one.front()) {
            case '0':
            case '#':
                add(digits, one);
                break;
            case '.':
                if (digits != Whole) {
                    add(Text, one);
                    break;
                }
                add(Point, one);
                digits = Fraction;
                break;
            case ',': {
                const auto end = std::min(text.find_first_not_of(',', index), text.size());
                const auto count = static_cast<std::int64_t>(end - index);
                if (count > 1 || (next == '.' && digits == Whole)) {
                    result.scale += 3 * count;
                } else {
                    result.hasSeparators = true;
                }
                index = end - 1;
                break;
            }
            case '%':
                if (std::exchange(result.isPercent, true)) {
                    return wrongMask(mask, "there can be only one '%'");
                }
                add(Text, one);
                break;
            case '-':
            case '+': {
                const auto sign = one == "-" ? Minus : Plus;
                add(std::exchange(hasSign, true) ? Text : sign, one);
                break;
            }
            case 'e':
            case 'E':
                if (next == '+' || next == '-') {
                    if (digits == Exponent) {
                        return wrongMask(mask, "there can be only one exponent");
                    }
                    add(ExponentStart, text.substr(index, 2));
                    digits = Exponent;
                    index++;
                } else if (text.data() + index + 1 == mask.data() + mask.size()) {
                    add(Text, one);
                } else {
                    return wrongMask(mask, "after " + quote(one) + " a '+' or '-' is missing. Write text in quotes");
                }
                break;
            default:
                add(Text, one);
                break;
            }
        }
    }
    if (result.has(ExponentStart) && (!result.has(Exponent) || !(result.has(Whole) || result.has(Fraction)))) {
        return wrongMask(mask, "an exponent needs digits before and after it");
    }
    return result;
}

/// The digits of a whole number for each place of a mask, which has `0` or `#`
/// for each. The first place has also those that are too many.
auto spread(const std::string_view digits, const std::string_view places, const bool hasSeparators) -> std::vector<std::string> {
    std::vector<std::string> result(places.size());
    for (auto rest = std::max(digits.size(), places.size()); rest > 0; rest--) {
        auto& target = result[places.size() - std::min(rest, places.size())];
        if (rest > digits.size()) {
            target += places[places.size() - rest] == '0' ? "0" : "";
            continue;
        }
        if (hasSeparators && rest % 3 == 0 && rest < digits.size()) {
            target += ',';
        }
        target += digits[digits.size() - rest];
    }
    return result;
}

/// Digits before the point.
auto wholeDigits(const Decimal& decimal) -> std::string {
    auto digits = decimal.digits.substr(0, static_cast<std::size_t>(std::max<std::int64_t>(decimal.point, 0)));
    digits.resize(static_cast<std::size_t>(std::max<std::int64_t>(decimal.point, 0)), '0');
    return digits;
}

/// All digits, without an exponent.
auto formatPlain(const double value) -> std::string {
    constexpr int kDigits = 16; // As for `Str`.
    const auto decimal = toDecimal(value, kDigits);
    if (decimal.digits.empty()) {
        return "0";
    }
    auto text = (value < 0 ? "-" : "") + wholeDigits(decimal);
    const auto decimals = std::ssize(decimal.digits) - decimal.point;
    if (decimals > 0) {
        text += '.';
        for (std::int64_t place = 1; place <= decimals; place++) {
            text += decimal.at(-place);
        }
    }
    return text;
}

auto formatWith(const NumberMask& mask, const double value) -> std::string {
    using enum NumberMask::Kind;
    constexpr int kAllDigits = 767; // No double has more.
    std::string places;
    std::string exponentPlaces;
    for (const auto& part : mask.parts) {
        if (part.kind == Whole || part.kind == Exponent) {
            (part.kind == Whole ? places : exponentPlaces) += part.text;
        }
    }
    const auto decimals = mask.count(Fraction);
    const auto hasExponent = mask.has(ExponentStart);

    auto decimal = toDecimal(value, kAllDigits);
    auto isZero = decimal.digits.empty();
    if (!isZero) {
        decimal.point -= mask.scale;
    }
    std::int64_t exponent = 0;
    if (hasExponent && !isZero) {
        const auto wanted = std::ssize(places);
        exponent = std::exchange(decimal.point, wanted) - wanted;
        decimal.roundTo(decimals);
        exponent += std::exchange(decimal.point, wanted) - wanted; // 9.99 can become 10.0.
    } else {
        const auto isTiny = decimal.point <= -std::max<std::int64_t>(decimals, 1);
        decimal.roundTo(decimals);
        isZero = isZero || (isTiny && decimal.digits.empty());
    }

    const auto isNegative = value < 0 && !isZero;
    const auto whole = spread(isZero ? "0" : wholeDigits(decimal), places.empty() ? "#" : places, mask.hasSeparators);
    const auto exponentDigits = spread(std::to_string(std::abs(exponent)), exponentPlaces.empty() ? "#" : exponentPlaces, false);
    auto needsSign = isNegative && !mask.has(Minus) && !mask.has(Plus);
    std::size_t wholeIndex = 0;
    std::size_t exponentIndex = 0;
    std::int64_t place = 0;
    std::string text;
    for (const auto& part : mask.parts) {
        if (needsSign && (part.kind == Whole || part.kind == Fraction || part.kind == Point)) {
            text += '-';
            needsSign = false;
        }
        switch (part.kind) {
        case Text:
            text += part.text;
            break;
        case Whole:
            text += whole[wholeIndex++];
            break;
        case Point:
            text += (places.empty() ? whole.front() : "") + part.text;
            break;
        case Fraction:
            place--;
            if (part.text == "0" || std::ssize(decimal.digits) > decimal.point - place - 1) { // `#` leaves out zeros at the end.
                text += decimal.at(place);
            }
            break;
        case ExponentStart:
            text += part.text.front();
            if (exponent < 0 || part.text.back() == '+') {
                text += exponent < 0 ? '-' : '+';
            }
            break;
        case Exponent:
            text += exponentDigits[exponentIndex++];
            break;
        case Minus:
            text += isNegative ? "-" : "";
            break;
        case Plus:
            text += isNegative ? '-' : '+';
            text.back() = isZero ? ' ' : text.back();
            break;
        }
    }
    return text;
}

// ---------------------------------------------------------------------------
// Dates
// ---------------------------------------------------------------------------

constexpr std::array<std::string_view, 7> kDays { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
constexpr std::array<std::string_view, 12> kMonths { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
constexpr std::size_t kShortName = 3;

constexpr std::chrono::sys_days kFirstDay { std::chrono::year { 1899 } / 12 / 30 };
constexpr std::int64_t kSecondsOfDay = std::int64_t { 24 } * 60 * 60;

struct DateTime {
    std::int64_t year = 0;
    std::int64_t month = 0;
    std::int64_t day = 0;
    std::int64_t weekday = 0; ///< From Sunday, which is 0.
    std::int64_t hour = 0;
    std::int64_t minute = 0;
    std::int64_t second = 0;
};

auto toDateTime(const double serial) -> DateTime {
    constexpr double kTolerance = 1e-4; // Seconds as a part of a day aren't exact.
    const auto seconds = static_cast<std::int64_t>(std::floor(serial * static_cast<double>(kSecondsOfDay) + kTolerance));
    const auto time = std::chrono::sys_seconds { kFirstDay } + std::chrono::seconds { seconds };
    const auto midnight = std::chrono::floor<std::chrono::days>(time);
    const std::chrono::year_month_day date { midnight };
    const std::chrono::hh_mm_ss clock { time - midnight };
    return {
        .year = static_cast<int>(date.year()),
        .month = static_cast<unsigned>(date.month()),
        .day = static_cast<unsigned>(date.day()),
        .weekday = std::chrono::weekday { midnight }.c_encoding(),
        .hour = clock.hours().count(),
        .minute = clock.minutes().count(),
        .second = clock.seconds().count(),
    };
}

auto twoDigits(const std::int64_t number) -> std::string {
    constexpr std::int64_t kTen = 10;
    return (number < kTen ? "0" : "") + std::to_string(number);
}

/// Longest form that a letter has in a mask for a date, up to `length`.
auto lengthOfForm(const char letter, const std::size_t length) -> std::size_t {
    const auto longest = [&](const std::initializer_list<std::size_t> forms) {
        std::size_t result = 1;
        for (const auto form : forms) {
            result = form <= length ? form : result;
        }
        return result;
    };
    switch (letter) {
    case 'd':
        return longest({ 1, 2, 3, 4, 5 });
    case 'm':
    case 'M':
        return longest({ 1, 2, 3, 4 });
    case 'y':
        return longest({ 1, 2, 4 });
    case 't':
        return longest({ 1, 2, 5 });
    default:
        return longest({ 1, 2 });
    }
}

/// Text for one letter of a mask that is there `length` times.
auto formatPart(const DateTime& date, const char letter, const std::size_t length, const bool isAfterHour, const bool isHalfDay) -> std::string {
    constexpr std::int64_t kNoon = 12;
    constexpr std::int64_t kCentury = 100;
    const auto number = [&](const std::int64_t value) { return length == 1 ? std::to_string(value) : twoDigits(value); };
    const auto name = [&](const std::string_view full) { return std::string { length == kShortName ? full.substr(0, kShortName) : full }; };
    const auto isName = length >= kShortName;
    switch (letter) {
    case 'd':
        if (length > 4) {
            return twoDigits(date.month) + "/" + twoDigits(date.day) + "/" + std::to_string(date.year);
        }
        return isName ? name(kDays[static_cast<std::size_t>(date.weekday)]) : number(date.day);
    case 'm':
    case 'M':
        if (isName) {
            return name(kMonths[static_cast<std::size_t>(date.month - 1)]);
        }
        return number(letter == 'm' && isAfterHour ? date.minute : date.month);
    case 'y':
        return length > 2 ? std::to_string(date.year) : twoDigits(date.year % kCentury);
    case 'h':
        return number(isHalfDay ? (date.hour + kNoon - 1) % kNoon + 1 : date.hour);
    case 'H':
        return number(date.hour);
    case 'n':
        return number(date.minute);
    case 's':
        return number(date.second);
    default:
        if (length > 2) {
            return twoDigits(date.hour) + ":" + twoDigits(date.minute) + ":" + twoDigits(date.second);
        }
        return std::string { date.hour < kNoon ? "AM" : "PM" }.substr(0, length);
    }
}

auto formatDate(const double serial, const std::vector<Piece>& pieces) -> std::string {
    constexpr std::string_view kLetters = "dmMyhHnst";
    const auto date = toDateTime(serial);
    std::string text;
    bool isAfterHour = false;

    // Calls `visit` for each run of a letter, and for `AM/PM` with the letter 0.
    const auto forEach = [&](const auto& visit, const auto& visitText) {
        for (const auto& piece : pieces) {
            for (std::size_t index = 0; index < piece.text.size();) {
                const auto rest = piece.text.substr(index);
                std::size_t length = 1;
                if (piece.isLiteral) {
                    length = rest.size();
                    visitText(rest);
                } else if (const auto halfDay = lengthOfHalfDay(rest); halfDay > 0) {
                    length = halfDay;
                    visit('\0', rest.substr(0, length));
                } else if (kLetters.contains(rest.front())) {
                    length = std::min(rest.find_first_not_of(rest.front()), rest.size());
                    visit(rest.front(), rest.substr(0, length));
                } else {
                    visitText(rest.substr(0, 1));
                }
                index += length;
            }
        }
    };
    // Hours count to 12 when the mask has a form of AM/PM. As in FreeBASIC, not
    // when `AM/PM` is the first part of a date in it.
    bool isHalfDay = false;
    bool isFirst = true;
    const auto lookForHalfDay = [&](const char letter, const std::string_view run) {
        const auto isWord = letter == '\0' && !isFirst;
        isHalfDay = isHalfDay || isWord || (letter == 't' && lengthOfForm(letter, run.size()) <= 2);
        isFirst = false;
    };
    forEach(lookForHalfDay, [&](const std::string_view literal) { isFirst = isFirst && literal != ":" && literal != "/"; });
    forEach(
        [&](const char letter, const std::string_view run) {
            if (letter == '\0') {
                const auto half = run.size() / 2;
                text += run.substr(date.hour < 12 ? 0 : half + 1, half);
                return;
            }
            const auto length = lengthOfForm(letter, run.size());
            text += run.substr(length); // FreeBASIC takes the last letters of a run that is too long.
            text += formatPart(date, letter, length, isAfterHour, isHalfDay);
            isAfterHour = letter == 'h' || letter == 'H';
        },
        [&](const std::string_view literal) { text += literal; }
    );
    return text;
}

} // namespace

auto fbide::script::formatNumber(const double value, const std::string_view mask) -> Result {
    if (!std::isfinite(value)) {
        return doubleToText(value);
    }
    if (mask.empty()) {
        return formatPlain(value);
    }
    const auto pieces = splitMask(mask);
    switch (kindOf(pieces)) {
    case MaskKind::Number: {
        const auto parsed = parseNumberMask(mask, pieces);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        const auto shown = parsed->isPercent ? value * 100 : value;
        return std::isfinite(shown) ? formatWith(*parsed, shown) : doubleToText(shown);
    }
    case MaskKind::Date: {
        // Years with four digits.
        constexpr double kFirst = -693'593;
        constexpr double kEnd = 2'958'466;
        if (value < kFirst || value >= kEnd) {
            return std::unexpected(doubleToText(value) + " isn't a date");
        }
        return formatDate(value, pieces);
    }
    case MaskKind::Text:
        break;
    }
    std::string text;
    for (const auto& piece : pieces) {
        text += piece.text;
    }
    return text;
}

auto fbide::script::toDateSerial(const std::tm& time) -> double {
    constexpr int kFirstYear = 1900;
    const std::chrono::sys_days day { std::chrono::year { time.tm_year + kFirstYear } / (time.tm_mon + 1) / time.tm_mday };
    const auto seconds = std::int64_t { time.tm_hour } * 3600 + std::int64_t { time.tm_min } * 60 + time.tm_sec;
    return static_cast<double>((day - kFirstDay).count()) + static_cast<double>(seconds) / static_cast<double>(kSecondsOfDay);
}

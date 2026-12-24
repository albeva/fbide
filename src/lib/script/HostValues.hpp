//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "script/Value.hpp"

/**
 * Which C++ types scripts know, and how values become those of a script and
 * back. `Environment` uses this. A host needs only `HostRecord` and `HostField`
 * to describe its records, and `ArrayView` or `ArrayEdit` for large arrays.
 */
namespace fbide::script {

/**
 * Describes a type of the host that scripts can use as a record. Specialize it
 * with a name and the fields that scripts see, all of types that scripts know:
 *
 *     template<>
 *     struct fbide::script::HostRecord<ProjectFile> {
 *         static constexpr auto kName = "Project.File";
 *         static constexpr std::tuple kFields { HostField { "path", &ProjectFile::path }, HostField { "size", &ProjectFile::size } };
 *     };
 *
 * The type needs a default constructor, and can't contain itself, not even in a
 * vector. Scripts get copies: the fields that aren't listed are lost when a
 * script gives a record back.
 */
template<typename T>
struct HostRecord;

template<typename T, typename Member>
struct HostField {
    constexpr HostField(const char* fieldName, Member T::* fieldMember)
    : name(fieldName)
    , member(fieldMember) {}

    const char* name;
    Member T::* member;
};

namespace detail {
    template<typename T>
    concept SimpleType = std::same_as<T, bool> || std::same_as<T, std::int64_t> || std::same_as<T, double> || std::same_as<T, std::string>;

    template<typename T>
    concept RecordOfHost = std::default_initializable<T> && requires {
        HostRecord<T>::kName;
        HostRecord<T>::kFields;
    };

    /// Not a vector or map. An enumeration is an `Integer`.
    template<typename T>
    concept SingleType = SimpleType<T> || std::is_enum_v<T> || RecordOfHost<T>;

    template<typename T>
    struct IsVector : std::false_type {};
    template<typename T>
    struct IsVector<std::vector<T>> : std::true_type {};

    template<typename T>
    struct IsMap : std::false_type {};
    template<typename Key, typename T, typename Compare>
    struct IsMap<std::map<Key, T, Compare>> : std::true_type {};

    template<typename T>
    struct IsHostType : std::bool_constant<SingleType<T>> {};
    template<typename T>
    struct IsHostType<std::vector<T>> : IsHostType<T> {};
    /// Not with `double` as the key, as a map of the host can't have `nan` there.
    template<typename Key, typename T, typename Compare>
    struct IsHostType<std::map<Key, T, Compare>> : std::bool_constant<(SimpleType<Key> || std::is_enum_v<Key>) && !std::same_as<Key, double> && IsHostType<T>::value> {};

    template<typename T>
    concept HostType = IsHostType<T>::value;
} // namespace detail

/// An array of a script as a function of the host sees it, without a copy.
template<detail::SimpleType T>
class ArrayView final {
public:
    using Element = T;

    explicit ArrayView(const Array& array)
    : m_array(&array) {}
    [[nodiscard]] auto lower() const -> std::int64_t { return m_array->lower(); }
    [[nodiscard]] auto values() const {
        if constexpr (std::is_arithmetic_v<T>) {
            return std::views::all(m_array->items<T>());
        } else {
            return m_array->items<Value>() | std::views::transform([](const Value& value) -> const T& { return value.as<T>(); });
        }
    }

private:
    const Array* m_array;
};

/// The same for a parameter `ArrayEdit<T>&`, which is by reference.
template<detail::SimpleType T>
class ArrayEdit final {
public:
    using Element = T;
    /// How the array stores an element.
    using Item = std::conditional_t<std::is_arithmetic_v<T>, T, Value>;

    explicit ArrayEdit(Array& array)
    : m_items(&array.items<Item>()) {}
    [[nodiscard]] auto items() const -> std::vector<Item>& { return *m_items; }
    [[nodiscard]] static auto valueOf(const Item& item) -> decltype(auto) {
        if constexpr (std::same_as<Item, T>) {
            return item;
        } else {
            return item.template as<T>();
        }
    }

private:
    std::vector<Item>* m_items;
};

/// A dictionary of a script with keys of this type, and values of any type.
template<detail::SimpleType T>
class DictionaryView final {
public:
    using Key = T;

    explicit DictionaryView(const Dictionary& dictionary)
    : m_entries(&dictionary.entries) {}
    [[nodiscard]] auto entries() const -> const std::map<Value, Value, Before>& { return *m_entries; }

private:
    const std::map<Value, Value, Before>* m_entries;
};

namespace detail {
    template<typename T>
    struct IsArrayView : std::false_type {};
    template<typename T>
    struct IsArrayView<ArrayView<T>> : std::true_type {};
    template<typename T>
    struct IsArrayEdit : std::false_type {};
    template<typename T>
    struct IsArrayEdit<ArrayEdit<T>> : std::true_type {};
    template<typename T>
    struct IsDictionaryView : std::false_type {};
    template<typename T>
    struct IsDictionaryView<DictionaryView<T>> : std::true_type {};

    /// Parameters that take what the script has. The first three are for any type.
    template<typename T>
    concept ScriptType = std::same_as<T, Value> || std::same_as<T, Array> || std::same_as<T, Dictionary> || IsArrayView<T>::value || IsArrayEdit<T>::value || IsDictionaryView<T>::value;

    template<RecordOfHost T>
    [[nodiscard]] auto recordOf() -> const RecordType&;

    template<typename T>
        requires HostType<T> || ScriptType<T>
    [[nodiscard]] auto typeOf() -> Type {
        if constexpr (std::same_as<T, bool>) {
            return { .base = BaseType::Boolean };
        } else if constexpr (std::same_as<T, std::int64_t> || std::is_enum_v<T>) {
            return { .base = BaseType::Integer };
        } else if constexpr (std::same_as<T, double>) {
            return { .base = BaseType::Double };
        } else if constexpr (std::same_as<T, std::string>) {
            return { .base = BaseType::String };
        } else if constexpr (std::same_as<T, Value>) {
            return { .base = BaseType::Any };
        } else if constexpr (std::same_as<T, Array>) {
            return typeOf<Value>().arrayOf();
        } else if constexpr (std::same_as<T, Dictionary>) {
            return typeOf<Value>().in(Container::AnyKeys);
        } else if constexpr (IsDictionaryView<T>::value) {
            return typeOf<Value>().in(keysOf(typeOf<typename T::Key>()));
        } else if constexpr (IsArrayView<T>::value || IsArrayEdit<T>::value) {
            return typeOf<typename T::Element>().arrayOf();
        } else if constexpr (IsVector<T>::value) {
            return typeOf<typename T::value_type>().arrayOf();
        } else if constexpr (IsMap<T>::value) {
            return typeOf<typename T::mapped_type>().in(keysOf(typeOf<typename T::key_type>()));
        } else {
            return { .base = BaseType::Record, .containers = 0, .record = &recordOf<T>() };
        }
    }

    /// The description of a record for scripts. There is one for the whole program.
    template<RecordOfHost T>
    auto recordOf() -> const RecordType& {
        static const RecordType kType = [] {
            RecordType type { .name = HostRecord<T>::kName };
            const auto add = [&]<typename Member>(const HostField<T, Member>& field) { type.add({ .name = field.name, .type = typeOf<Member>() }); };
            std::apply([&](const auto&... field) { (add(field), ...); }, HostRecord<T>::kFields);
            return type;
        }();
        return kType;
    }

    template<HostType T>
    [[nodiscard]] auto toValue(T value) -> Value {
        if constexpr (SimpleType<T>) {
            return value;
        } else if constexpr (std::is_enum_v<T>) {
            return static_cast<std::int64_t>(value);
        } else if constexpr (IsVector<T>::value) {
            using Item = typename T::value_type;
            if constexpr (std::is_arithmetic_v<Item>) {
                return Array { typeOf<Item>(), std::move(value) };
            } else {
                std::vector<std::conditional_t<std::is_enum_v<Item>, std::int64_t, Value>> items;
                items.reserve(value.size());
                for (auto& item : value) {
                    if constexpr (std::is_enum_v<Item>) {
                        items.push_back(static_cast<std::int64_t>(item));
                    } else {
                        items.push_back(toValue<Item>(std::move(item)));
                    }
                }
                return Array { typeOf<Item>(), std::move(items) };
            }
        } else if constexpr (IsMap<T>::value) {
            Dictionary dictionary { .type = typeOf<T>() };
            for (auto& [key, item] : value) {
                dictionary.entries.emplace(toValue<typename T::key_type>(key), toValue<typename T::mapped_type>(std::move(item)));
            }
            return dictionary;
        } else {
            Record record { .type = &recordOf<T>(), .fields = {} };
            const auto add = [&]<typename Member>(const HostField<T, Member>& field) { record.fields.push_back(toValue<Member>(std::move(value.*field.member))); };
            std::apply([&](const auto&... field) { (add(field), ...); }, HostRecord<T>::kFields);
            return record;
        }
    }

    /// The content of a value, to look at. Of one that isn't const, to change it.
    template<typename T, typename V>
    [[nodiscard]] auto contentOf(V& value) -> auto& {
        if constexpr (std::is_const_v<V>) {
            return value.template as<T>();
        } else {
            return value.template change<T>();
        }
    }

    /// What a value has, as a type of the host. Copies it from a `const Value`,
    /// and moves it out of any other.
    template<HostType T, typename V>
        requires std::same_as<std::remove_const_t<V>, Value>
    [[nodiscard]] auto fromValue(V& value) -> T {
        const auto give = [](auto& content) -> T {
            if constexpr (std::is_const_v<V>) {
                return content;
            } else {
                return std::move(content);
            }
        };
        if constexpr (SimpleType<T>) {
            return give(contentOf<T>(value));
        } else if constexpr (std::is_enum_v<T>) {
            return static_cast<T>(value.template as<std::int64_t>());
        } else if constexpr (IsVector<T>::value) {
            using Item = typename T::value_type;
            auto& array = contentOf<Array>(value);
            if constexpr (std::is_arithmetic_v<Item>) {
                return give(array.template items<Item>());
            } else if constexpr (std::is_enum_v<Item>) {
                T list;
                list.reserve(array.size());
                std::ranges::transform(array.template items<std::int64_t>(), std::back_inserter(list), [](const std::int64_t item) { return static_cast<Item>(item); });
                return list;
            } else {
                T list;
                list.reserve(array.size());
                for (auto& item : array.template items<Value>()) {
                    list.push_back(fromValue<Item>(item));
                }
                return list;
            }
        } else if constexpr (IsMap<T>::value) {
            T map;
            for (auto& [key, item] : contentOf<Dictionary>(value).entries) {
                map.emplace(fromValue<typename T::key_type>(key), fromValue<typename T::mapped_type>(item));
            }
            return map;
        } else {
            T result {};
            auto source = contentOf<Record>(value).fields.begin();
            const auto read = [&]<typename Member>(const HostField<T, Member>& field) { result.*field.member = fromValue<Member>(*source++); };
            std::apply([&](const auto&... field) { (read(field), ...); }, HostRecord<T>::kFields);
            return result;
        }
    }
} // namespace detail

} // namespace fbide::script

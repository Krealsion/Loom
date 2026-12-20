// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_WEAVE_SHAPE_HPP
#define ZEN_WEAVE_SHAPE_HPP

// Schema-from-struct: write a shape once as a plain C++ struct and derive the rest. It adds no
// schema type, value type or validator: schemas are built through SchemaBuilder (so a derived
// schema has the same content id as the hand-built one), and struct and Value convert at the
// edges, the Value going to the same admit.
//
//   struct Ping {
//       std::int64_t seq;
//       ZEN_SHAPE(Ping, /*version=*/1, ZEN_FIELD(seq));
//   };
//
// The ZEN_FIELD list names each member once more, to capture its name as a string; that
// repetition is confined to zen_fields(), and ZEN_FIELDS(a, b, c) names a run of them at once. A
// member is a required field, except a std::optional<T> member, which is an optional field of T's
// type: std::nullopt is the field absent. docs/guides/writing-a-weave.md,
// docs/reference/values-and-admission.md#required-and-optional-fields
//
// A union is a struct with one std::variant member and one line; a case is named by its
// shape's name, or every case by the names the line lists, in order (a scalar case, two cases
// of one type, and a std::monostate case, which carries nothing, need them):
//
//   struct Moment {
//       std::variant<KeyPressed, PointerMoved> is;
//       ZEN_UNION(Moment, 1, is);
//   };
//
// An enumeration is a union whose cases carry nothing, written beside its enum, whose
// enumerators it lists: `ZEN_ENUM(Outcome, 1, delivered, refused);`. A field that holds a value
// of any registered shape is a loom::Any. docs/reference/values-and-admission.md#unions-and-the-open-field

#include <zen/schema.hpp>
#include <zen/value.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace loom {

/// A type carrying a ZEN_SHAPE registration: a record.
template <class T>
concept RecordShape = requires {
    { T::zen_version } -> std::convertible_to<std::uint32_t>;
    { T::zen_name } -> std::convertible_to<const char*>;
    T::zen_fields();
};

/// A type carrying a ZEN_UNION registration: one std::variant member, its cases.
template <class T>
concept UnionShape = requires {
    { T::zen_version } -> std::convertible_to<std::uint32_t>;
    { T::zen_name } -> std::convertible_to<const char*>;
    T::zen_union();
    T::zen_case_names;
};

/// An enum written with ZEN_ENUM: a union whose cases carry nothing.
template <class E>
concept Enumeration = std::is_enum_v<E> && requires(E* e) { zen_enum_info(e); };

/// A shape a struct declares: a record, a union, or an enumeration.
template <class T>
concept Shape = RecordShape<T> || UnionShape<T> || Enumeration<T>;

// Forward declarations break the mutual recursion among the derivations below
// (a Message field's type/conversion refers back to these for the nested shape).
template <class T>
std::shared_ptr<const loom::Schema> schema_of();
template <class T>
loom::Value to_value(const T& obj);
template <Shape T>
T from_value(const loom::Value& v);

/// A field's value of any shape the registry holds (Kind::Any): an admitted value, which
/// nothing can change, shared by every copy. The gate checks the shape it holds against the
/// registry the bus admits by, and the bus lets a weave nest only a shape it may itself send.
/// An empty Any leaves its field absent. docs/reference/values-and-admission.md#the-open-field
class Any {
public:
    Any() = default;
    /// Hold `v`, made into a node of its own (never adopted).
    explicit Any(loom::Value v) : value_(std::make_shared<const loom::Value>(std::move(v))) {}
    /// Hold a struct's value.
    template <Shape T>
    static Any of(const T& obj) {
        return Any(to_value(obj));
    }

    bool has_value() const noexcept { return value_ != nullptr; }
    /// The value held, or nullptr.
    const loom::Value* value() const noexcept { return value_.get(); }
    /// The shape of the value held, or nullptr.
    const loom::Schema* shape() const noexcept { return value_ ? &value_->schema() : nullptr; }
    /// Whether it holds a value of T's shape, one definition with it.
    template <Shape T>
    bool holds() const {
        return value_ && same_identity(value_->schema(), *schema_of<T>());
    }
    /// The value held as T. Throws std::invalid_argument if it holds another shape or none.
    template <Shape T>
    T as() const {
        if (!holds<T>()) {
            throw std::invalid_argument(std::string("loom::Any holds ") +
                                        (value_ ? value_->schema().name() : "nothing") +
                                        ", not " + schema_of<T>()->name());
        }
        return from_value<T>(*value_);
    }

    /// The cell of a field holding it. Throws std::invalid_argument when it holds nothing.
    loom::Cell cell() const {
        if (!value_) {
            throw std::invalid_argument("loom::Any holds no value");
        }
        return loom::Cell::message(*value_);
    }
    /// What a field's cell holds, shared: an admitted value never changes.
    static Any from(const loom::Cell& c) {
        Any a;
        a.value_ = c.as_message();
        return a;
    }

private:
    std::shared_ptr<const loom::Value> value_;
};

/// The two access-tag bits a field registration may carry: metadata beside the shape, never
/// part of it.
namespace access {
inline constexpr std::uint8_t kNone = 0;
inline constexpr std::uint8_t kExpose = 1; ///< opt IN to write (manipulation)
inline constexpr std::uint8_t kHide = 2;   ///< opt OUT of raw read (value is message-only)
} // namespace access

/// One registered field: its wire name, a pointer to the member, and its access tags. The tags
/// are invisible to build_schema(), so a tagged struct has the same content id as an untagged
/// one: they govern access to live state, not wire identity.
template <class C, class M>
struct FieldEntry {
    const char* name;
    M C::*ptr;
    std::uint8_t access = access::kNone;
    using member_type = M;
    using class_type = C;
};

template <class C, class M>
constexpr FieldEntry<C, M> field_entry(const char* name, M C::*ptr,
                                       std::uint8_t access_bits = access::kNone) {
    return FieldEntry<C, M>{name, ptr, access_bits};
}

// ---- Kind deduced from the C++ member type --------------------------------

namespace detail {
template <class T>
inline constexpr bool holds_optional = false;
template <class T>
inline constexpr bool holds_optional<std::optional<T>> = true;
template <class T>
inline constexpr bool holds_optional<std::vector<T>> = holds_optional<T>;

template <class T>
struct field_type_check {
    static_assert(!holds_optional<T>,
                  "loom: std::optional<T> makes a ZEN_SHAPE member's field optional and is "
                  "allowed only as the member's own type: a list's element "
                  "(std::vector<std::optional<T>>) or an optional's value "
                  "(std::optional<std::optional<T>>) cannot be absent");
    using type = T;
};

template <class>
inline constexpr bool dependent_false = false;
} // namespace detail

/// What a registered member says about its field: the type the field's kind is deduced from,
/// and whether the field may be absent. A std::optional<T> member is an optional field of T's
/// type; any other member is a required field of its own type. Every derivation below reads a
/// member through it.
template <class M>
struct member_field {
    using type = typename detail::field_type_check<M>::type;
    static constexpr bool optional = false;
};
template <class T>
struct member_field<std::optional<T>> {
    using type = typename detail::field_type_check<T>::type;
    static constexpr bool optional = true;
};

template <class M>
struct type_ref_for {
    static loom::TypeRef get() {
        static_assert(Shape<M>,
                      "loom: unsupported field type; use a supported scalar "
                      "(std::int64_t/double/std::string/bool), loom::Bytes, std::vector<T>, "
                      "or a registered ZEN_SHAPE struct; a ZEN_SHAPE member may also be "
                      "std::optional<T> of one of them, which makes its field optional");
        return loom::type_message(schema_of<M>());
    }
};
// A ZEN_SHAPE member's own std::optional is unwrapped before its type is asked for.
template <class T>
struct type_ref_for<std::optional<T>> {
    static loom::TypeRef get() {
        static_assert(detail::dependent_false<T>,
                      "loom: std::optional<T> is a field's optionality, not a field type: only "
                      "a ZEN_SHAPE member's own type may be std::optional<T>, and a list's "
                      "element never is");
        return {};
    }
};
template <>
struct type_ref_for<std::int64_t> {
    static loom::TypeRef get() { return loom::type_of(loom::Kind::Int); }
};
template <>
struct type_ref_for<double> {
    static loom::TypeRef get() { return loom::type_of(loom::Kind::Float); }
};
template <>
struct type_ref_for<std::string> {
    static loom::TypeRef get() { return loom::type_of(loom::Kind::Text); }
};
template <>
struct type_ref_for<bool> {
    static loom::TypeRef get() { return loom::type_of(loom::Kind::Bool); }
};
// loom::Bytes is std::vector<std::uint8_t>; this full specialization wins over the
// std::vector<T> partial below, so a byte vector is Bytes, not List<Int>.
template <>
struct type_ref_for<loom::Bytes> {
    static loom::TypeRef get() { return loom::type_of(loom::Kind::Bytes); }
};
template <>
struct type_ref_for<loom::Any> {
    static loom::TypeRef get() { return loom::type_any(); }
};
template <class T>
struct type_ref_for<std::vector<T>> {
    static loom::TypeRef get() { return loom::type_list(type_ref_for<T>::get()); }
};

// ---- struct member <-> Cell -----------------------------------------------

// Forward declarations of the recursive (List / Message) overloads, so a List of
// Messages resolves regardless of definition order (the shapes may live in a
// namespace ADL would not reach).
template <class T>
loom::Cell to_cell(const std::vector<T>& v);
template <Shape U>
loom::Cell to_cell(const U& u);
template <class T>
void from_cell(std::vector<T>& d, const loom::Cell& c);
template <Shape U>
void from_cell(U& d, const loom::Cell& c);

inline loom::Cell to_cell(std::int64_t v) { return loom::Cell::integer(v); }
inline loom::Cell to_cell(double v) { return loom::Cell::real(v); }
inline loom::Cell to_cell(const std::string& v) { return loom::Cell::text(v); }
inline loom::Cell to_cell(bool v) { return loom::Cell::boolean(v); }
inline loom::Cell to_cell(const loom::Bytes& v) { return loom::Cell::bytes(v); }
inline loom::Cell to_cell(const loom::Any& v) { return v.cell(); }
template <class T>
loom::Cell to_cell(const std::vector<T>& v) {
    loom::Cell::Array arr;
    arr.reserve(v.size());
    for (const auto& e : v) {
        arr.push_back(to_cell(e));
    }
    return loom::Cell::list(std::move(arr));
}
template <Shape U>
loom::Cell to_cell(const U& u) {
    return loom::Cell::message(to_value(u));
}

inline void from_cell(std::int64_t& d, const loom::Cell& c) { d = c.as_int(); }
inline void from_cell(double& d, const loom::Cell& c) { d = c.as_float(); }
inline void from_cell(std::string& d, const loom::Cell& c) { d = c.as_text(); }
inline void from_cell(bool& d, const loom::Cell& c) { d = c.as_bool(); }
inline void from_cell(loom::Bytes& d, const loom::Cell& c) { d = c.as_bytes(); }
inline void from_cell(loom::Any& d, const loom::Cell& c) { d = loom::Any::from(c); }
template <class T>
void from_cell(std::vector<T>& d, const loom::Cell& c) {
    const loom::Cell::Array& arr = c.as_list();
    d.clear();
    d.reserve(arr.size());
    for (const loom::Cell& e : arr) {
        T tmp{};
        from_cell(tmp, e);
        d.push_back(std::move(tmp));
    }
}
template <Shape U>
void from_cell(U& d, const loom::Cell& c) {
    d = from_value<U>(*c.as_message());
}

// ---- the derivations -------------------------------------------------------

namespace detail {
/// The field a registered member derives: its name, its type, and whether it is required.
template <class M>
loom::Field field_of(const char* name) {
    return loom::Field{name, type_ref_for<typename member_field<M>::type>::get(),
                       /*required=*/!member_field<M>::optional, /*carries=*/true};
}
} // namespace detail

// ---- unions and enumerations --------------------------------------------------

namespace detail {
/// The case names a ZEN_UNION line lists, in order; none when the line lists none.
template <class... N>
constexpr std::array<const char*, sizeof...(N)> case_names(N... names) {
    return {names...};
}

/// The std::variant a ZEN_UNION names.
template <UnionShape T>
using union_variant_t = std::remove_cvref_t<decltype(std::declval<T&>().*(T::zen_union()))>;

template <class A>
loom::Field case_field(const char* name) {
    if constexpr (std::is_same_v<A, std::monostate>) {
        return loom::case_bare(name);
    } else {
        return loom::case_of(name, type_ref_for<A>::get());
    }
}

template <UnionShape T, std::size_t I>
const char* case_name() {
    using A = std::variant_alternative_t<I, union_variant_t<T>>;
    if constexpr (T::zen_case_names.size() != 0) {
        return T::zen_case_names[I];
    } else {
        static_assert(Shape<A>,
                      "loom: a ZEN_UNION case is named by its shape's name, and this case is not "
                      "a shape: list every case's name on the ZEN_UNION line");
        return A::zen_name;
    }
}

/// An enumeration's members, as ZEN_ENUM lists them: each enumerator and its spelling.
template <class E, std::size_t N>
struct EnumInfo {
    const char* name;
    std::uint32_t version;
    std::array<E, N> values;
    std::array<std::string_view, N> spellings;
};

/// The enumerator spellings in "a, b, c" (a ZEN_ENUM line, stringified), in order.
template <std::size_t N>
constexpr std::array<std::string_view, N> split_spellings(std::string_view list) {
    std::array<std::string_view, N> out{};
    std::size_t at = 0;
    for (std::size_t i = 0; i < N; ++i) {
        while (at < list.size() && (list[at] == ' ' || list[at] == ',')) {
            ++at;
        }
        std::size_t end = at;
        while (end < list.size() && list[end] != ',' && list[end] != ' ') {
            ++end;
        }
        out[i] = list.substr(at, end - at);
        at = end;
    }
    return out;
}

template <class E>
std::size_t enum_index(E e) {
    const auto info = zen_enum_info(static_cast<E*>(nullptr));
    for (std::size_t i = 0; i < info.values.size(); ++i) {
        if (info.values[i] == e) {
            return i;
        }
    }
    return info.values.size();
}
} // namespace detail

namespace detail {
template <UnionShape T, std::size_t... I>
void union_cases(std::vector<loom::Field>& cases, std::index_sequence<I...>) {
    (cases.push_back(case_field<std::variant_alternative_t<I, union_variant_t<T>>>(
         case_name<T, I>())),
     ...);
}
} // namespace detail

template <UnionShape T>
std::shared_ptr<const loom::Schema> build_union_schema() {
    using V = detail::union_variant_t<T>;
    constexpr std::size_t n = std::variant_size_v<V>;
    static_assert(T::zen_case_names.size() == 0 || T::zen_case_names.size() == n,
                  "loom: a ZEN_UNION line names every case or none");
    std::vector<loom::Field> cases;
    cases.reserve(n);
    detail::union_cases<T>(cases, std::make_index_sequence<n>{});
    return loom::make_union(T::zen_name, T::zen_version, std::move(cases));
}

template <Enumeration E>
std::shared_ptr<const loom::Schema> build_enum_schema() {
    const auto info = zen_enum_info(static_cast<E*>(nullptr));
    std::vector<loom::Field> cases;
    cases.reserve(info.spellings.size());
    for (std::string_view s : info.spellings) {
        cases.push_back(loom::case_bare(std::string(s)));
    }
    return loom::make_union(info.name, info.version, std::move(cases));
}

template <class T>
std::shared_ptr<const loom::Schema> build_record_schema();

template <class T>
std::shared_ptr<const loom::Schema> build_schema() {
    static_assert(Shape<T>, "loom: type is not a ZEN_SHAPE (no zen_fields/zen_version)");
    if constexpr (UnionShape<T>) {
        return build_union_schema<T>();
    } else if constexpr (Enumeration<T>) {
        return build_enum_schema<T>();
    } else {
        return build_record_schema<T>();
    }
}

template <class T>
std::shared_ptr<const loom::Schema> build_record_schema() {
    loom::SchemaBuilder builder(T::zen_name, T::zen_version);
    std::apply(
        [&](auto&&... fe) {
            (builder.add(detail::field_of<typename std::decay_t<decltype(fe)>::member_type>(
                 fe.name)),
             ...);
        },
        T::zen_fields());
    return builder.build();
}

/// The canonical schema for a shape, built once. Two structurally-identical
/// shapes (struct-derived or hand-built) share this content-id and door.
template <class T>
std::shared_ptr<const loom::Schema> schema_of() {
    static const std::shared_ptr<const loom::Schema> s = build_schema<T>();
    return s;
}

namespace detail {
template <class M>
void put_member(loom::Value& v, const char* name, const M& member) {
    if constexpr (member_field<M>::optional) {
        if (member.has_value()) {
            v.set(name, to_cell(*member));
        }
    } else if constexpr (std::is_same_v<M, loom::Any>) {
        if (member.has_value()) { // an empty Any leaves its field absent, for the gate to refuse
            v.set(name, to_cell(member));
        }
    } else {
        v.set(name, to_cell(member));
    }
}

template <class M>
void take_member(M& member, const loom::Value& v, const char* name) {
    const loom::Cell* c = v.get(name);
    if constexpr (std::is_same_v<M, loom::Any>) {
        member = c == nullptr ? loom::Any{} : loom::Any::from(*c);
    } else if constexpr (member_field<M>::optional) {
        // Absent is std::nullopt, whatever the member's initializer holds.
        if (c == nullptr) {
            member.reset();
        } else {
            from_cell(member.emplace(), *c);
        }
    } else {
        from_cell(member, *c);
    }
}
} // namespace detail

namespace detail {
// One case of a union struct into its Value, if it is the alternative the variant holds.
template <UnionShape T, std::size_t I>
void put_case(loom::Value& v, const loom::Schema& s, const union_variant_t<T>& held) {
    if (held.index() != I) {
        return;
    }
    using A = std::variant_alternative_t<I, union_variant_t<T>>;
    if constexpr (std::is_same_v<A, std::monostate>) {
        v.choose(s.fields()[I].name);
    } else {
        v.set(s.fields()[I].name, to_cell(std::get<I>(held)));
    }
}
template <UnionShape T, std::size_t... I>
void put_union(loom::Value& v, const loom::Schema& s, const union_variant_t<T>& held,
               std::index_sequence<I...>) {
    (put_case<T, I>(v, s, held), ...);
}

// The variant's alternative for the Value's case, if it is case I.
template <UnionShape T, std::size_t I>
void take_case(union_variant_t<T>& held, const loom::Value& v, std::size_t chosen) {
    if (chosen != I) {
        return;
    }
    auto& alt = held.template emplace<I>();
    using A = std::variant_alternative_t<I, union_variant_t<T>>;
    if constexpr (!std::is_same_v<A, std::monostate>) {
        from_cell(alt, *v.at(I));
    }
}
template <UnionShape T, std::size_t... I>
void take_union(union_variant_t<T>& held, const loom::Value& v, std::size_t chosen,
                std::index_sequence<I...>) {
    (take_case<T, I>(held, v, chosen), ...);
}
} // namespace detail

/// Convert a struct to a Value claiming its derived schema: an optional member holding
/// std::nullopt leaves its field absent. Adds no validation; the caller hands the Value to the
/// same admit.
template <class T>
loom::Value to_value(const T& obj) {
    static_assert(Shape<T>, "loom: to_value requires a ZEN_SHAPE struct");
    const std::shared_ptr<const loom::Schema> schema = schema_of<T>();
    loom::Value v(schema);
    if constexpr (UnionShape<T>) {
        using V = detail::union_variant_t<T>;
        // A variant left valueless by an exception holds no case, which the gate refuses.
        detail::put_union<T>(v, *schema, obj.*(T::zen_union()),
                             std::make_index_sequence<std::variant_size_v<V>>{});
    } else if constexpr (Enumeration<T>) {
        const std::size_t i = detail::enum_index(obj);
        // An enumerator ZEN_ENUM does not list holds no case, which the gate refuses.
        if (i < schema->fields().size()) {
            v.choose(schema->fields()[i].name);
        }
    } else {
        std::apply([&](auto&&... fe) { (detail::put_member(v, fe.name, obj.*(fe.ptr)), ...); },
                   T::zen_fields());
    }
    return v;
}

/// Convert an already-gated Value to its struct. Precondition: `v` has passed the gate against
/// schema_of<T>() (every required field present, every present field well-typed). An absent
/// optional field is std::nullopt.
template <Shape T>
T from_value(const loom::Value& v) {
    T obj{};
    if constexpr (UnionShape<T>) {
        using V = detail::union_variant_t<T>;
        // The gate saw exactly one case.
        detail::take_union<T>(obj.*(T::zen_union()), v, v.chosen().value(),
                              std::make_index_sequence<std::variant_size_v<V>>{});
    } else if constexpr (Enumeration<T>) {
        obj = zen_enum_info(static_cast<T*>(nullptr)).values[v.chosen().value()];
    } else {
        std::apply([&](auto&&... fe) { (detail::take_member(obj.*(fe.ptr), v, fe.name), ...); },
                   T::zen_fields());
    }
    return obj;
}

// ---- the access model (ZEN_EXPOSE / ZEN_HIDE) -------------------------------
// With no tag a field can be read by a poke and not written. ZEN_EXPOSE opts in to writing;
// ZEN_HIDE opts out of raw reading, so the value is reached only by asking the weave. Each works
// on one field or, bare in the state struct, on all of them (OR'd onto every field). The tags
// govern values only: a field's existence, name, type and tags are always visible, and
// access_of<T>() returns every field. docs/guides/diagnostics.md#5-live-inspection

/// The whole-state tag bits of a shape (kNone if untagged). The flag must be a constant
/// expression that is true, not merely a member that exists, so a hand-written
/// `zen_expose_all = false`, or a field named `zen_expose_all`, never exposes every field.
template <class T>
constexpr std::uint8_t shape_access_bits() {
    std::uint8_t bits = access::kNone;
    if constexpr (requires { requires T::zen_expose_all; }) {
        bits |= access::kExpose;
    }
    if constexpr (requires { requires T::zen_hide_all; }) {
        bits |= access::kHide;
    }
    return bits;
}

/// True iff the shape carries a whole-state tag; used to refuse a bare ZEN_EXPOSE(); or
/// ZEN_HIDE(); placed in the weave class instead of the state struct.
template <class T>
constexpr bool has_whole_state_tag() {
    return (requires { requires T::zen_expose_all; }) || (requires { requires T::zen_hide_all; });
}

/// One field's access record, always visible.
struct FieldAccess {
    std::string name;
    loom::TypeRef type;
    bool writable = false; ///< ZEN_EXPOSE (field- or whole-state scope): manipulable
    bool hidden = false;   ///< ZEN_HIDE (field- or whole-state scope): value is message-only
};

/// The full access table of a shape: every field, tagged or not, with its tags. Nothing filters
/// it.
template <Shape T>
std::vector<FieldAccess> access_of() {
    std::vector<FieldAccess> out;
    constexpr std::uint8_t shape_bits = shape_access_bits<T>();
    std::apply(
        [&](auto&&... fe) {
            (out.push_back(FieldAccess{
                 fe.name,
                 detail::field_of<typename std::decay_t<decltype(fe)>::member_type>(fe.name).type,
                 ((fe.access | shape_bits) & access::kExpose) != 0,
                 ((fe.access | shape_bits) & access::kHide) != 0}),
             ...);
        },
        T::zen_fields());
    return out;
}

} // namespace loom

/// Register a member of the enclosing ZEN_SHAPE struct (names it once more).
#define ZEN_FIELD(member) ::loom::field_entry(#member, &ZenSelf::member)

/// Register several untagged members in one list, in the order written: the same entries a
/// ZEN_FIELD for each would make, so the same content id. It stands beside tagged ones:
///     ZEN_SHAPE(Shot, 1, ZEN_FIELDS(x, y, angle), ZEN_EXPOSE(speed));
/// It names at least one member and at most 256.
#define ZEN_FIELDS(...) ZEN_DETAIL_RESCAN(ZEN_DETAIL_FIELDS_EACH(__VA_ARGS__))
#define ZEN_DETAIL_FIELDS_EACH(member, ...)                                                        \
    ZEN_FIELD(member) __VA_OPT__(, ZEN_DETAIL_FIELDS_AGAIN ZEN_DETAIL_PARENS(__VA_ARGS__))
#define ZEN_DETAIL_FIELDS_AGAIN() ZEN_DETAIL_FIELDS_EACH
#define ZEN_DETAIL_PARENS ()
// A macro is never expanded inside its own expansion, so each member past the first waits for
// one more reading of the line: these read it enough times for the 256 ZEN_FIELDS promises.
#define ZEN_DETAIL_RESCAN(...) ZEN_DETAIL_RESCAN_A(ZEN_DETAIL_RESCAN_A(ZEN_DETAIL_RESCAN_A(        \
    ZEN_DETAIL_RESCAN_A(__VA_ARGS__))))
#define ZEN_DETAIL_RESCAN_A(...) ZEN_DETAIL_RESCAN_B(ZEN_DETAIL_RESCAN_B(ZEN_DETAIL_RESCAN_B(      \
    ZEN_DETAIL_RESCAN_B(__VA_ARGS__))))
#define ZEN_DETAIL_RESCAN_B(...) ZEN_DETAIL_RESCAN_C(ZEN_DETAIL_RESCAN_C(ZEN_DETAIL_RESCAN_C(      \
    ZEN_DETAIL_RESCAN_C(__VA_ARGS__))))
#define ZEN_DETAIL_RESCAN_C(...) ZEN_DETAIL_RESCAN_D(ZEN_DETAIL_RESCAN_D(ZEN_DETAIL_RESCAN_D(      \
    ZEN_DETAIL_RESCAN_D(__VA_ARGS__))))
#define ZEN_DETAIL_RESCAN_D(...) __VA_ARGS__

// The two access tags each have two scopes, chosen by whether an argument is given:
//   field scope, in place of ZEN_FIELD in the registration list:
//       ZEN_SHAPE(S, 1, ZEN_EXPOSE(rate), ZEN_HIDE(raw_total), ZEN_FIELD(label));
//   whole-state scope, a bare line inside the state struct (the ZEN_SHAPE type, not the weave
//   class, where it would do nothing; WeaveBase refuses that at compile time):
//       ZEN_EXPOSE();   // every field manipulable
//       ZEN_HIDE();     // every field's value message-only
#define ZEN_DETAIL_CAT(a, b) a##b

/// Opt a field (or, bare, every field of the weave's state) IN to write.
#define ZEN_EXPOSE(...) ZEN_DETAIL_CAT(ZEN_DETAIL_EXPOSE_, __VA_OPT__(FIELD))(__VA_ARGS__)
#define ZEN_DETAIL_EXPOSE_FIELD(member)                                                            \
    ::loom::field_entry(#member, &ZenSelf::member, ::loom::access::kExpose)
#define ZEN_DETAIL_EXPOSE_()                                                                        \
    static constexpr bool zen_expose_all = true;                                                    \
    static_assert(true, "") /* swallow the trailing semicolon */

/// Opt a field (or, bare, every field of the weave's state) OUT of raw read.
#define ZEN_HIDE(...) ZEN_DETAIL_CAT(ZEN_DETAIL_HIDE_, __VA_OPT__(FIELD))(__VA_ARGS__)
#define ZEN_DETAIL_HIDE_FIELD(member)                                                              \
    ::loom::field_entry(#member, &ZenSelf::member, ::loom::access::kHide)
#define ZEN_DETAIL_HIDE_()                                                                          \
    static constexpr bool zen_hide_all = true;                                                      \
    static_assert(true, "") /* swallow the trailing semicolon */

/// Declare a struct with one std::variant member as a union shape: exactly one of the variant's
/// alternatives, each a case. Each case is named by its shape's name, unless the line lists a
/// name for every case, in order: `ZEN_UNION(Pick, 1, is, "left", "right")`. A std::monostate
/// alternative is a case that carries nothing.
#define ZEN_UNION(ShapeName, ShapeVersion, member, ...)                                            \
    using ZenSelf = ShapeName;                                                                      \
    static constexpr const char* zen_name = #ShapeName;                                             \
    static constexpr ::std::uint32_t zen_version = (ShapeVersion);                                  \
    static constexpr auto zen_union() { return &ZenSelf::member; }                                  \
    static constexpr auto zen_case_names = ::loom::detail::case_names(__VA_ARGS__);                 \
    static_assert(true, "") /* swallow the trailing semicolon */

/// Declare an enum as an enumeration: a union shape whose cases carry nothing, one an
/// enumerator, named as spelled and in the order listed. Written at namespace scope beside the
/// enum (it defines a function found through the enum's namespace).
#define ZEN_ENUM(EnumName, EnumVersion, ...)                                                       \
    [[maybe_unused]] inline auto zen_enum_info(EnumName*) {                                         \
        using enum EnumName;                                                                        \
        constexpr auto values = ::std::array{__VA_ARGS__};                                          \
        return ::loom::detail::EnumInfo<EnumName, values.size()>{                                   \
            #EnumName, (EnumVersion), values,                                                       \
            ::loom::detail::split_spellings<values.size()>(#__VA_ARGS__)};                          \
    }                                                                                               \
    static_assert(true, "") /* swallow the trailing semicolon */

/// Declare a struct as a Zen shape. The version is required and part of the identity: a shape
/// is never changed in place, and a new version is a new content id.
///
/// `zen_fields()` is a function template with a defaulted parameter, called as
/// `T::zen_fields()`, so a unit instantiates a shape's field list only where something uses it
/// and pays little for a shape it only sees. A registration spelled out by hand in a header
/// declares `zen_fields` the same way; a plain `static auto zen_fields()` is still a shape.
#define ZEN_SHAPE(ShapeName, ShapeVersion, ...)                                                    \
    using ZenSelf = ShapeName;                                                                      \
    static constexpr const char* zen_name = #ShapeName;                                             \
    static constexpr ::std::uint32_t zen_version = (ShapeVersion);                                  \
    template <int ZenLazy = 0>                                                                      \
    static auto zen_fields() { return ::std::make_tuple(__VA_ARGS__); }                             \
    static_assert(true, "") /* swallow the trailing semicolon */

#endif // ZEN_WEAVE_SHAPE_HPP

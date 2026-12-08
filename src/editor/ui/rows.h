#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <imgui.h>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "ui/field_label.h"

#include "ui/value_widgets.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

/// Which values of a reflected struct differ across a selection. Entry i stands for field i, and its bit c for the field's c-th value, such as a vector's component.
using MixedFields = std::array<uint8_t, 64>;

namespace RowsDetail {

inline constexpr uint8_t ALL_VALUES = 0xFF;

/// Whether the member pointer @p ptr is @p Member.
template <auto Member, typename Ptr>
constexpr bool isMember(Ptr ptr) {
    if constexpr (std::is_same_v<Ptr, decltype(Member)>) return ptr == Member;
    else return false;
}

/// The index of @p Member among T's reflected fields, or -1 when T does not reflect it. Not recursive: Clang would build the field list again at every step.
template <typename T, auto Member>
constexpr int fieldIndex() {
    const auto matches = std::apply(
        [](
            const auto&... field
        ) { return std::array<bool, sizeof...(field)>{isMember<Member>(field.ptr)...}; },
        Reflect::Traits<T>::fields()
    );
    for (std::size_t i = 0; i < matches.size(); ++i) {
        if (matches[i]) return static_cast<int>(i);
    }
    return -1;
}

/// Whether an edit of a field of type @p Value is copied to the rest of the selection. A list or an entity reference is not: it would replace another entity's whole list.
template <typename Value>
constexpr bool carried() {
    return !Reflect::IsVector<Value>::value && !std::is_same_v<Value, EntityId>;
}

/// The bit of @p Member in a card's mask of shared edits, or 0 for a field whose edits are not shared (carried).
template <typename T, auto Member>
constexpr uint64_t shareBit() {
    constexpr int INDEX = fieldIndex<T, Member>();
    static_assert(INDEX >= 0, "a member of its struct's reflect block");
    static_assert(INDEX < 64, "a card's shared mask holds a bit for each of its struct's first 64 fields");
    using Value = std::decay_t<decltype(std::declval<T&>().*Member)>;
    return carried<Value>() ? uint64_t{1} << INDEX : 0;
}

/// Whether @p a and @p b hold the same value, field by field and item by item.
template <typename V>
bool sameValue(const V& a, const V& b) {
    if constexpr (Reflect::IS_REFLECTED<V>) {
        const auto same = [&](const auto&... field) {
            return (sameValue(a.*(field.ptr), b.*(field.ptr)) && ...);
        };
        return std::apply(same, Reflect::Traits<V>::fields());
    } else if constexpr (Reflect::IsVector<V>::value || std::is_array_v<V>) {
        const auto same = [](const auto& x, const auto& y) { return sameValue(x, y); };
        return std::size(a) == std::size(b) && std::equal(std::begin(a), std::end(a), std::begin(b), same);
    } else {
        return a == b;
    }
}

/**
 * @brief Mark in @p mixed each field of T that differs between @p a and @p b, as a whole. Fields whose edits are not shared (carried) are skipped.
 *
 * @param a     The T of one entity.
 * @param b     The T of another entity.
 * @param mixed Receives the marks. Those already there stay.
 */
template <typename T>
void markDiffering(const T& a, const T& b, MixedFields& mixed) {
    constexpr auto fields = Reflect::Traits<T>::fields();
    constexpr std::size_t COUNT = std::tuple_size_v<decltype(fields)>;
    static_assert(COUNT <= std::tuple_size_v<MixedFields>, "a mark for each field");
    std::size_t index = 0;
    const auto mark = [&](const auto& field) {
        using Value = std::decay_t<decltype(a.*(field.ptr))>;
        if constexpr (carried<Value>()) {
            if (!sameValue(a.*(field.ptr), b.*(field.ptr))) mixed[index] = ALL_VALUES;
        }
        ++index;
    };
    std::apply([&](const auto&... field) { (mark(field), ...); }, fields);
}

/// What a fold of Rows (more, section) counts of its rows before it draws its heading.
struct Folded {
    bool counting   = false;  ///< While true, rows are counted here instead of being drawn.
    int  rows       = 0;
    bool overridden = false;  ///< Whether a prefab instance overrides one of the rows.
    bool mixed      = false;  ///< Whether one of the rows differs across the selection.
};

} // namespace RowsDetail

/**
 * @brief Draws the rows of a reflected T in a component's card. Each row names its member at compile time.
 *
 * An edit made in a row is copied to the rest of the selection (shared). An edit made by the card's own code (edited) changes the active entity alone.
 *
 * @tparam T The component. An unreflected one can use value() and edited() only.
 */
template <typename T>
class Rows {
    public:
        /**
         * @param value      Edited in place.
         * @param overridden The keys of the fields that a prefab instance overrides.
         * @param assets     Lists assets and entities. Null when T refers to neither.
         * @param mixed      The values that differ across the selection. Null when nothing was compared.
         */
        Rows(
            T& value,
            std::vector<std::string> overridden,
            const RowSources* assets,
            const MixedFields* mixed = nullptr
        )
            : m_value(value)
            , m_overridden(std::move(overridden))
            , m_assets(assets)
            , m_mixed(mixed) {}
        ~Rows() = default;

        Rows(const Rows& other) = delete;
        Rows& operator=(const Rows& other) = delete;

        Rows(Rows && other) = delete;
        Rows& operator=(Rows && other) = delete;

    public:
        /**
         * @brief Draw a row for @p Member, with the widget its type calls for.
         *
         * @param format The printf format of a number, or null for the type's default.
         * @param shown  How to show the value where the type leaves a choice.
         * @return Whether it was edited this frame.
         */
        template <auto Member>
        bool row(const char* format = nullptr, Shown shown = Shown::Plain) {
            return rowWith<Member>([&](auto& value, const FieldInfo& info, MixedParts mixed) {
                return editWidget(info, value, RowLook{format, shown, mixed}, m_assets);
            });
        }

        /**
         * @brief Draw a row for @p Member with the card's own @p widget.
         *
         * @param widget Draws the control and returns whether it edited the member. Called with the member, its FieldInfo and the parts that differ across the selection.
         * @return Whether it was edited this frame.
         */
        template <auto Member, typename Widget>
        bool rowWith(Widget&& widget) {
            constexpr int INDEX = RowsDetail::fieldIndex<T, Member>();
            static_assert(INDEX >= 0, "a row names a member of its struct's reflect block");
            const FieldInfo info  = infoOf<Member>();
            const uint8_t   mixed = mixedValues(INDEX);
            if (m_folded.counting) {
                ++m_folded.rows;
                m_folded.overridden |= isOverridden(info.name);
                m_folded.mixed      |= mixed != 0;
                return false;
            }

            const std::string label = fieldLabel(info.name);
            const RowAsk asked = rowLabel(label.c_str(), info.tip, isOverridden(info.name), mixed != 0);
            ImGui::PushID(info.name);
            bool changed = widget(m_value.*Member, info, MixedParts{mixed});
            rowTooltip(info.tip, false, mixed != 0);
            ImGui::PopID();
            if (asked == RowAsk::Reset) {
                m_value.*Member = T{}.*Member;
                changed = true;
            }
            if (asked == RowAsk::Revert) m_revert = info.name;
            if (changed) m_shared |= RowsDetail::shareBit<T, Member>();
            if (changed && RowsDetail::shareBit<T, Member>() == 0) m_edited = true;
            return changed;
        }

        /// Draw row() as a slider across the field's range.
        template <auto Member>
        bool slider(const char* format = nullptr) { return row<Member>(format, Shown::Slider); }

        /// Draw row() for an angle that is stored in radians and shown in degrees.
        template <auto Member>
        bool angle(const char* format = nullptr) { return row<Member>(format, Shown::Angle); }

        /**
         * @brief Draw the card's rarely used rows at its end, folded under one line (moreFold).
         *
         * @p rows also runs once to count its rows, so it may only draw rows, and notes through note().
         *
         * @param rows Draws the rows. It takes no arguments.
         */
        template <typename Fn>
        void more(Fn&& rows) {
            const RowsDetail::Folded counted = count(rows);
            if (moreFold(counted.rows, counted.overridden, counted.mixed)) rows();
        }

        /**
         * @brief Draw a section of a long card: a heading that folds its rows (sectionFold).
         *
         * @p rows also runs once to count its rows, so it may only draw rows, and notes through note().
         *
         * @param label       The heading, which is also its id within the card.
         * @param defaultOpen Whether it starts open.
         * @param rows        Draws the rows. It takes no arguments.
         */
        template <typename Fn>
        void section(const char* label, bool defaultOpen, Fn&& rows) {
            const RowsDetail::Folded counted = count(rows);
            if (sectionFold(label, defaultOpen, counted.overridden, counted.mixed)) rows();
        }

        /// Draw a note among the card's rows (cardNote).
        void note(Note kind, const char* text) {
            if (!m_folded.counting) cardNote(kind, "%s", text);
        }

        /**
         * @brief Draw rows for the reflected struct that @p Member holds. The struct counts as one field: it is marked, reverted and shared as one.
         *
         * @param rowsOfMember Draws the rows. Called with a Rows over the member.
         * @return Whether any of its rows was edited.
         */
        template <auto Member, typename Fn>
        bool nested(Fn&& rowsOfMember) {
            constexpr int INDEX = RowsDetail::fieldIndex<T, Member>();
            static_assert(INDEX >= 0, "a nested struct is a member of its struct's reflect block");
            const bool changed = rowsOf<INDEX>(m_value.*Member, rowsOfMember);
            if (changed) m_shared |= RowsDetail::shareBit<T, Member>();
            return changed;
        }

        /**
         * @brief Draw rows for each element of the list that @p Member holds. The list counts as one field, and an edit changes the active entity alone.
         *
         * @param rowsOfItem Draws one element's rows. Called with a Rows over the element, and the element's index.
         * @return Whether any element was edited.
         */
        template <auto Member, typename Fn>
        bool each(Fn&& rowsOfItem) {
            constexpr int INDEX = RowsDetail::fieldIndex<T, Member>();
            static_assert(INDEX >= 0, "a list is a member of its struct's reflect block");
            auto& list    = m_value.*Member;
            bool  changed = false;
            for (std::size_t i = 0; i < list.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                changed |= rowsOf<INDEX>(list[i], [&](auto& item) { rowsOfItem(item, i); });
                ImGui::PopID();
            }
            if (changed) m_edited = true;
            return changed;
        }

        /// Give @p Member to the card's own widgets, which report an edit with edited().
        template <auto Member>
        auto& custom() { return m_value.*Member; }

        /// The name, range and tooltip that @p Member's VKM_F gives.
        template <auto Member>
        static FieldInfo infoOf() {
            constexpr int INDEX = RowsDetail::fieldIndex<T, Member>();
            static_assert(INDEX >= 0, "a member of its struct's reflect block");
            constexpr auto field = std::get<INDEX>(Reflect::Traits<T>::fields());
            return FieldInfo{field.name.data(), field.tip, field.min, field.max};
        }

        /// Report that the card's own code changed the value, of this entity alone.
        void edited() { m_edited = true; }

        /// Report that the card's own widget changed @p Member. The edit is shared as a row's is.
        template <auto Member>
        void edited() {
            m_shared |= RowsDetail::shareBit<T, Member>();
        }

        T& value() { return m_value; }

        /// The fields whose edits are shared with the selection. Bit i stands for reflected field i.
        uint64_t shared() const { return m_shared; }

        /// Whether a row or the card's own code changed the value this frame.
        bool changed() const { return m_edited || m_shared != 0; }

        /// The key of the field to revert to the prefab's value, if a row's menu asked.
        const std::optional<std::string>& fieldToRevert() const { return m_revert; }

    private:
        template <typename>
        friend class Rows;

    private:
        bool isOverridden(const char* key) const {
            if (m_whole) return true;
            for (const std::string& field : m_overridden) {
                if (field == key) return true;
            }
            return false;
        }

        /// Run @p rows with its rows counted instead of drawn.
        template <typename Fn>
        RowsDetail::Folded count(Fn&& rows) {
            m_folded = RowsDetail::Folded{true};
            rows();
            const RowsDetail::Folded counted = m_folded;
            m_folded = RowsDetail::Folded{};
            return counted;
        }

        /// Which values of reflected field @p index differ across the selection.
        uint8_t mixedValues(int index) const {
            if (m_mixedWhole) return RowsDetail::ALL_VALUES;
            return m_mixed ? (*m_mixed)[static_cast<std::size_t>(index)] : 0;
        }

        /**
         * @brief Draw rows for @p value, a part of reflected field @p INDEX. Overridden, differing or reverted, the field counts as a whole.
         *
         * @return Whether any of its rows was edited.
         */
        template <int INDEX, typename Inner, typename Fn>
        bool rowsOf(Inner& value, Fn&& draw) {
            constexpr auto field = std::get<INDEX>(Reflect::Traits<T>::fields());
            Rows<Inner> inner(value, {}, m_assets);
            inner.m_whole      = isOverridden(field.name.data());
            inner.m_mixedWhole = mixedValues(INDEX) != 0;
            inner.m_folded     = RowsDetail::Folded{m_folded.counting};
            draw(inner);
            m_folded.rows       += inner.m_folded.rows;
            m_folded.overridden |= inner.m_folded.overridden;
            m_folded.mixed      |= inner.m_folded.mixed;
            if (inner.fieldToRevert()) m_revert = std::string(field.name);
            return inner.changed();
        }

    private:
        T&                         m_value;
        std::vector<std::string>   m_overridden;
        const RowSources*          m_assets     = nullptr;
        const MixedFields*         m_mixed      = nullptr;
        uint64_t                   m_shared     = 0;
        bool                       m_edited     = false;
        bool                       m_whole      = false;  ///< Marks every row as overridden: the value is a part of an overridden field.
        bool                       m_mixedWhole = false;  ///< Marks every row as differing: the value is a part of a field that differs across the selection.
        RowsDetail::Folded         m_folded;              ///< Filled while a fold (more, section) counts its rows.
        std::optional<std::string> m_revert;
};

} // namespace Vkm::Engine

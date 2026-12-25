#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "ui/field_label.h"
#include "undo/field_parts.h"

#include "ui/value_widgets.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"

namespace Vkm::Engine {

namespace RowsDetail {

/// Whether the member pointer @p ptr is @p Member.
template <auto Member, typename Ptr>
constexpr bool isMember(Ptr ptr) {
    if constexpr (std::is_same_v<Ptr, decltype(Member)>) return ptr == Member;
    else return false;
}

/**
 * @brief The index of @p Member among T's reflected fields, or -1 when T does not reflect it.
 *
 * Not recursive: Clang would build the field list again at every step.
 */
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

/// The index of the first part of @p Member, one of T's reflected fields, among T's parts (FieldParts).
template <typename T, auto Member>
constexpr std::size_t firstPart() {
    static_assert(fieldIndex<T, Member>() >= 0, "a member of its struct's reflect block");
    static_assert(partCount<T>() <= FieldParts().size(), "a bit for each part of T");
    std::size_t first = 0;
    bool found = false;
    const auto pass = [&](const auto& field) {
        found = found || isMember<Member>(field.ptr);
        if (!found) first += partCount(field);
    };
    std::apply([&](const auto&... field) { (pass(field), ...); }, Reflect::Traits<T>::fields());
    return first;
}

/**
 * @brief Whether an edit of a field of type @p Value is copied to the rest of the selection.
 *
 * A list or an entity reference is not: it would replace another entity's whole list.
 */
template <typename Value>
constexpr bool carried() {
    return !Reflect::IsVector<Value>::value && !std::is_same_v<Value, EntityId>;
}

/**
 * @brief Mark in @p mixed each part of T that differs between @p a and @p b.
 *
 * Fields whose edits are not shared (carried) are skipped.
 *
 * @param a     The T of one entity.
 * @param b     The T of another entity.
 * @param mixed Receives the marks. Those already there stay.
 */
template <typename T>
void markDiffering(const T& a, const T& b, FieldParts& mixed) {
    const auto compare = [&](std::size_t part, const auto& x, const auto& y) {
        if (!Reflect::same(x, y)) mixed.set(part);
    };
    std::size_t first = 0;
    const auto mark = [&](const auto& field) {
        using Value = std::decay_t<decltype(a.*(field.ptr))>;
        if constexpr (carried<Value>()) forEachPart(first, compare, a.*(field.ptr), b.*(field.ptr));
        first += partCount(field);
    };
    std::apply([&](const auto&... field) { (mark(field), ...); }, Reflect::Traits<T>::fields());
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
 * @brief Draws the rows of a reflected T in a component's card.
 *
 * Each row names its member at compile time.
 *
 * What a row's edit changed goes to the rest of the selection too (shared), and nothing else of its field: the edited numbers of a vector, or the turn of a rotation. An edit made by the card's own code (edited) changes the active entity alone.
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
         * @param mixed      The parts that differ across the selection.
         */
        Rows(
            T& value,
            std::vector<std::string> overridden,
            const RowSources* assets,
            const FieldParts& mixed = {}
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
         * @param widget Draws the control and returns the parts of the member that it edited (EditedParts), or a bool for the whole. Called with the member, its FieldInfo and the parts that differ across the selection.
         * @return Whether it was edited this frame.
         */
        template <auto Member, typename Widget>
        bool rowWith(Widget&& widget) {
            const FieldInfo  info  = infoOf<Member>();
            const MixedParts mixed = mixedIn<Member>();
            if (m_folded.counting) {
                ++m_folded.rows;
                m_folded.overridden |= isOverridden(info.name);
                m_folded.mixed      |= mixed != 0;
                return false;
            }

            const std::string label = fieldLabel(info.name);
            const RowAsk asked = rowLabel(label.c_str(), info.tip, isOverridden(info.name), mixed != 0);
            ImGui::PushID(info.name);
            EditedParts parts = widget(m_value.*Member, info, mixed);
            rowTooltip(info.tip, false, mixed != 0);
            ImGui::PopID();
            const bool reset = asked == RowAsk::Reset;
            if (reset) {
                m_value.*Member = T{}.*Member;
                parts = true;
            }
            if (asked == RowAsk::Revert) m_revert = info.name;
            markEdited<Member>(parts, reset);
            return static_cast<bool>(parts);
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
         * @brief Draw rows for the reflected struct that @p Member holds.
         *
         * The struct is reverted as one field.
         *
         * @param rowsOfMember Draws the rows. Called with a Rows over the member.
         * @return Whether any of its rows was edited.
         */
        template <auto Member, typename Fn>
        bool nested(Fn&& rowsOfMember) {
            using Inner = std::decay_t<decltype(m_value.*Member)>;
            constexpr std::size_t FIRST = RowsDetail::firstPart<T, Member>();
            Rows<Inner> inner(m_value.*Member, {}, m_assets, m_mixed >> FIRST);
            drawInner<Member>(inner, rowsOfMember);
            m_shared.given  |= inner.m_shared.given << FIRST;
            m_shared.turned |= inner.m_shared.turned << FIRST;
            m_edited        |= inner.m_edited;
            return inner.changed();
        }

        /**
         * @brief Draw rows for each element of the list that @p Member holds.
         *
         * The list counts as one field, and an edit changes the active entity alone.
         *
         * @param rowsOfItem Draws one element's rows, and returns whether to take that element out. Called with a Rows over the element, and the element's index.
         * @return Whether any element was edited or taken out.
         */
        template <auto Member, typename Fn>
        bool each(Fn&& rowsOfItem) {
            auto& list    = m_value.*Member;
            bool  changed = false;
            const bool removed = drawEntries(list, [&](std::size_t i) {
                bool goes = false;
                Rows<std::decay_t<decltype(list[i])>> inner(list[i], {}, m_assets);
                drawInner<Member>(inner, [&](auto& item) { goes = rowsOfItem(item, i); });
                changed |= inner.changed();
                return goes;
            });
            if (changed || removed) m_edited = true;
            return changed || removed;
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

        /**
         * @brief Report that the card's own widget changed @p Member.
         *
         * The edit is shared as a row's is.
         */
        template <auto Member>
        void edited() { markEdited<Member>(true, false); }

        T& value() { return m_value; }

        /// What of this frame's edits the rest of the selection gets.
        const SharedParts& shared() const { return m_shared; }

        /// Whether a row or the card's own code changed the value this frame.
        bool changed() const { return m_edited || m_shared.any(); }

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

        /**
         * @brief The parts of @p Member that differ across the selection.
         *
         * A member of one part sets every bit, because its widget may show it as several numbers.
         */
        template <auto Member>
        MixedParts mixedIn() const {
            constexpr std::size_t FIRST = RowsDetail::firstPart<T, Member>();
            constexpr std::size_t COUNT = partCount<std::decay_t<decltype(m_value.*Member)>>();
            if (COUNT == 1) return m_mixed[FIRST] ? ~MixedParts{0} : 0;
            MixedParts differing = 0;
            for (std::size_t i = 0; i < COUNT; ++i) {
                if (m_mixed[FIRST + i]) differing |= MixedParts{1} << i;
            }
            return differing;
        }

        /**
         * @brief Mark @p parts of @p Member as edited: for the whole selection, or for this entity alone when the member is not shared (carried).
         *
         * @param reset Whether the edit set the member's default, which the others get of a rotation too, and not the turn.
         */
        template <auto Member>
        void markEdited(EditedParts parts, bool reset) {
            using Value = std::decay_t<decltype(m_value.*Member)>;
            constexpr std::size_t FIRST = RowsDetail::firstPart<T, Member>();
            if constexpr (std::is_same_v<Value, glm::quat>) {
                if (parts) (reset ? m_shared.given : m_shared.turned).set(FIRST);
            } else if constexpr (RowsDetail::carried<Value>()) {
                static_assert(partCount<Value>() <= 32, "a widget has a bit for each part of its value");
                for (std::size_t i = 0; i < partCount<Value>(); ++i) {
                    if (parts.bits >> i & 1u) m_shared.given.set(FIRST + i);
                }
            } else if (parts) {
                m_edited = true;
            }
        }

        /**
         * @brief Draw @p inner, the rows of a value inside @p Member.
         *
         * Overridden or reverted, the member counts as a whole.
         */
        template <auto Member, typename Inner, typename Fn>
        void drawInner(Rows<Inner>& inner, Fn&& draw) {
            const char* name = infoOf<Member>().name;
            inner.m_whole  = isOverridden(name);
            inner.m_folded = RowsDetail::Folded{m_folded.counting};
            draw(inner);
            m_folded.rows       += inner.m_folded.rows;
            m_folded.overridden |= inner.m_folded.overridden;
            m_folded.mixed      |= inner.m_folded.mixed;
            if (inner.fieldToRevert()) m_revert = name;
        }

    private:
        T&                         m_value;
        std::vector<std::string>   m_overridden;
        const RowSources*          m_assets = nullptr;
        FieldParts                 m_mixed;           ///< The parts that differ across the selection.
        SharedParts                m_shared;          ///< What was edited this frame for the whole selection.
        bool                       m_edited = false;  ///< Whether this entity alone was edited this frame.
        bool                       m_whole  = false;  ///< Marks every row as overridden: the value is a part of an overridden field.
        RowsDetail::Folded         m_folded;          ///< Filled while a fold (more, section) counts its rows.
        std::optional<std::string> m_revert;
};

} // namespace Vkm::Engine

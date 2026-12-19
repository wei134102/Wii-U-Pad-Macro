/*
 * Redesigned WUPS macro slot UI & step editor (fixes empty-slot data loss bug).
 *
 * SPDX-License-Identifier: MIT
 */

#include <algorithm>
#include <cstdio>
#include <string>

#include <vpad/input.h>
#include <wups/config.h>
#include <wupsxx/cafe_glyphs.h>
#include <wupsxx/input.hpp>
#include <wupsxx/text_item.hpp>

#include "cfg.hpp"
#include "i18n.hpp"
#include "macro_editor_item.hpp"
#include "macro_script.hpp"

namespace {

    void
    clear_slot(int slot)
    {
        cfg::save_macro_slot(slot, "");
    }

    void
    undo_slot(int slot)
    {
        std::string script = cfg::get_macro_slot(slot);
        if (script.empty()) return;
        const std::size_t pos = script.rfind(',');
        if (pos == std::string::npos) {
            script.clear();
        } else {
            script.resize(pos);
        }
        cfg::save_macro_slot(slot, script);
    }

    constexpr int k_btn_count = 12;

    constexpr std::uint32_t k_btn_bits[k_btn_count] = {
        VPAD_BUTTON_A, VPAD_BUTTON_B, VPAD_BUTTON_X, VPAD_BUTTON_Y,
        VPAD_BUTTON_L, VPAD_BUTTON_R, VPAD_BUTTON_ZL, VPAD_BUTTON_ZR,
        VPAD_BUTTON_UP, VPAD_BUTTON_DOWN, VPAD_BUTTON_LEFT, VPAD_BUTTON_RIGHT,
    };

    constexpr const char *k_btn_names[k_btn_count] = {
        "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "↑", "↓", "←", "→",
    };

    enum class field : int {
        step_nav = 0,
        gap,
        hold,
        keys,
        left_stick,
        right_stick,
        count,
    };

    void
    stick_enum_to_xy(int e, float *x, float *y) noexcept
    {
        *x = 0.f;
        *y = 0.f;
        switch (e) {
        case 1: *y = 1.f; break;
        case 2: *x = -1.f; break;
        case 3: *y = -1.f; break;
        case 4: *x = 1.f; break;
        case 5: *y = 1.f; *x = -1.f; break;
        case 6: *y = 1.f; *x = 1.f; break;
        case 7: *y = -1.f; *x = -1.f; break;
        case 8: *y = -1.f; *x = 1.f; break;
        default: break;
        }
    }

    int
    stick_xy_to_enum(float x, float y) noexcept
    {
        const bool up = y > 0.5f, down = y < -0.5f, left = x < -0.5f, right = x > 0.5f;
        if (up && left) return 5;
        if (up && right) return 6;
        if (down && left) return 7;
        if (down && right) return 8;
        if (up) return 1;
        if (left) return 2;
        if (down) return 3;
        if (right) return 4;
        return 0;
    }

    const char *
    stick_label(int e) noexcept
    {
        static constexpr const char *k_zh[9] = {
            "居中", "↑", "←", "↓", "→", "↖", "↗", "↙", "↘",
        };
        static constexpr const char *k_en[9] = {
            "Center", "U", "L", "D", "R", "UL", "UR", "DL", "DR",
        };
        const int idx = std::clamp(e, 0, 8);
        return (i18n::current_lang() == i18n::Lang::ZH) ? k_zh[idx] : k_en[idx];
    }

    void
    set_stick_enum(macro_script::Step &st, bool right, int e)
    {
        float x = 0.f, y = 0.f;
        stick_enum_to_xy(e, &x, &y);
        if (right) { st.right_x = x; st.right_y = y; }
        else { st.left_x = x; st.left_y = y; }
    }

    int
    get_stick_enum(const macro_script::Step &st, bool right) noexcept
    {
        return stick_xy_to_enum(right ? st.right_x : st.left_x, right ? st.right_y : st.left_y);
    }

    bool
    step_meaningful(const macro_script::Step &st) noexcept
    {
        return macro_script::step_has_input(st) || st.pre_gap_ms > 0u;
    }

    int
    max_sel_index(int step_count) noexcept
    {
        return (step_count >= static_cast<int>(macro_script::max_steps)) ? (step_count - 1) : step_count;
    }

    void
    clear_follow(macro_script::Step &st) noexcept
    {
        st.mask_follow = 0u;
        st.follow_delay_ms = 0u;
        st.follow_left_x = 0.f;
        st.follow_left_y = 0.f;
        st.follow_right_x = 0.f;
        st.follow_right_y = 0.f;
    }

    void
    commit_pending_if_needed(macro_script::Step *steps, int *step_count)
    {
        // Fixes the original data-loss bug: when editing a new step at steps[*step_count]
        // and pressing B directly without pressing '+', commit it before saving!
        if (*step_count < static_cast<int>(macro_script::max_steps) &&
            step_meaningful(steps[*step_count])) {
            ++(*step_count);
        }
        while (*step_count > 0 && !step_meaningful(steps[*step_count - 1])) {
            --(*step_count);
        }
    }

    void
    insert_after(macro_script::Step *steps, int *step_count, int *sel)
    {
        if (*step_count >= static_cast<int>(macro_script::max_steps)) return;
        const int pos = *sel + 1;
        for (int i = *step_count; i > pos; --i) {
            steps[i] = steps[i - 1];
        }
        steps[pos] = macro_script::Step{};
        steps[pos].hold_ms = 80;
        ++(*step_count);
        *sel = pos;
    }

    void
    erase_at(macro_script::Step *steps, int *step_count, int *sel)
    {
        if (*sel < 0 || *sel >= *step_count) return;
        for (int i = *sel; i < *step_count - 1; ++i) {
            steps[i] = steps[i + 1];
        }
        steps[*step_count - 1] = macro_script::Step{};
        --(*step_count);
        if (*sel >= *step_count) {
            *sel = std::max(0, *step_count - 1);
        }
    }

    std::string
    format_slot_summary(int slot)
    {
        const std::string script = cfg::get_macro_slot(slot);
        if (script.empty()) {
            return i18n::tr(i18n::Key::SlotEmpty);
        }
        macro_script::Step tmp[macro_script::max_steps];
        std::size_t n = 0;
        macro_script::parse(script, tmp, &n);
        if (n == 0) {
            return i18n::tr(i18n::Key::SlotEmpty);
        }
        std::uint32_t total_ms = 0;
        for (std::size_t i = 0; i < n; ++i) {
            total_ms += tmp[i].pre_gap_ms + tmp[i].hold_ms +
                        (macro_script::step_has_follow_phase(tmp[i]) ? tmp[i].follow_delay_ms : 0u);
        }
        char buf[64];
        if (i18n::current_lang() == i18n::Lang::ZH) {
            std::snprintf(buf, sizeof(buf), "共 %u 步 · 总计 %.2fs",
                          static_cast<unsigned>(n), static_cast<double>(total_ms) / 1000.0);
        } else {
            std::snprintf(buf, sizeof(buf), "%u steps · %.2fs",
                          static_cast<unsigned>(n), static_cast<double>(total_ms) / 1000.0);
        }
        return buf;
    }

    std::string
    format_slot_preview(int slot)
    {
        const std::string script = cfg::get_macro_slot(slot);
        if (script.empty()) return "-";
        macro_script::Step tmp[macro_script::max_steps];
        std::size_t n = 0;
        macro_script::parse(script, tmp, &n);
        if (n == 0) return "-";

        std::string out;
        const std::size_t limit = std::min<std::size_t>(n, 3);
        for (std::size_t i = 0; i < limit; ++i) {
            if (i > 0) out += " → ";
            out += macro_script::describe_step_zh(tmp[i]);
        }
        if (n > limit) {
            out += " ...";
        }
        return out;
    }

} // namespace


namespace macro_editor {

    graph_editor_item::graph_editor_item(int slot, const std::string &label) :
        item{label},
        slot_index{slot}
    {}

    std::unique_ptr<graph_editor_item>
    graph_editor_item::create(int slot, const std::string &label)
    {
        return std::make_unique<graph_editor_item>(slot, label);
    }

    void
    graph_editor_item::load_from_slot()
    {
        std::fill_n(steps, macro_script::max_steps, macro_script::Step{});
        step_count = 0;
        sel        = 0;
        cur_field  = static_cast<int>(field::step_nav);
        key_bi     = 0;
        std::size_t n = 0;
        macro_script::parse(cfg::get_macro_slot(slot_index), steps, &n);
        step_count = static_cast<int>(std::min(n, macro_script::max_steps));
        if (step_count < static_cast<int>(macro_script::max_steps)) {
            steps[step_count].hold_ms = 80;
        }
        sel = std::clamp(sel, 0, std::max(0, max_sel_index(step_count)));
    }

    void
    graph_editor_item::save_to_slot()
    {
        commit_pending_if_needed(steps, &step_count);
        cfg::save_macro_slot(
            slot_index,
            macro_script::serialize(steps, static_cast<std::size_t>(std::max(0, step_count))));
    }

    void
    graph_editor_item::on_focus_changed()
    {
        if (has_focus()) load_from_slot();
        else save_to_slot();
    }

    void
    graph_editor_item::on_close()
    {
        if (has_focus()) save_to_slot();
    }

    void
    graph_editor_item::get_display(char *buf, std::size_t size) const
    {
        if (size == 0) return;
        std::snprintf(buf, size, CAFE_GLYPH_BTN_A " %s",
                      i18n::tr(i18n::Key::MacroGraphUnfocused));
    }

    void
    graph_editor_item::get_focused_display(char *buf, std::size_t size) const
    {
        if (size == 0) return;
        const int ms = max_sel_index(step_count);
        const bool is_new = (sel >= step_count);
        const macro_script::Step &st = steps[std::clamp(sel, 0, static_cast<int>(macro_script::max_steps) - 1)];
        const auto f = static_cast<field>(std::clamp(cur_field, 0, static_cast<int>(field::count) - 1));

        char stepTag[24];
        if (is_new) {
            std::snprintf(stepTag, sizeof(stepTag), "[+%d]", sel + 1);
        } else {
            std::snprintf(stepTag, sizeof(stepTag), "[%d/%d]", sel + 1, step_count);
        }

        switch (f) {
        case field::step_nav: {
            const std::string desc = step_meaningful(st) ? macro_script::describe_step_zh(st)
                                                         : i18n::tr(i18n::Key::Empty);
            std::snprintf(buf, size, "%s %s | ←→切步 ZR切项 +/-增删 B保存",
                          stepTag, desc.c_str());
            break;
        }
        case field::gap:
            std::snprintf(buf, size, "%s 间隔:%ums | ←→±10 L/R±50 ZR下项",
                          stepTag, static_cast<unsigned>(st.pre_gap_ms));
            break;
        case field::hold:
            std::snprintf(buf, size, "%s 按住:%ums | ←→±10 L/R±50 ZR下项",
                          stepTag, static_cast<unsigned>(st.hold_ms));
            break;
        case field::keys: {
            std::string active;
            for (int i = 0; i < k_btn_count; ++i) {
                if (st.mask & k_btn_bits[i]) {
                    if (!active.empty()) active.push_back('+');
                    active += k_btn_names[i];
                }
            }
            if (active.empty()) active = "-";
            const bool cur_on = (st.mask & k_btn_bits[key_bi]) != 0u;
            std::snprintf(buf, size, "%s 选[%s:%s] A开关 ←→换键 | 已选:%s",
                          stepTag, k_btn_names[key_bi], cur_on ? "开" : "关", active.c_str());
            break;
        }
        case field::left_stick:
            std::snprintf(buf, size, "%s 左摇杆: %s | ←→切换 ZR下项",
                          stepTag, stick_label(get_stick_enum(st, false)));
            break;
        case field::right_stick:
            std::snprintf(buf, size, "%s 右摇杆: %s | ←→切换 ZR下项",
                          stepTag, stick_label(get_stick_enum(st, true)));
            break;
        default:
            std::snprintf(buf, size, "%s", i18n::tr(i18n::Key::MacroOsHelp));
            break;
        }
        (void)ms;
    }

    wups::focus_status
    graph_editor_item::on_input(const wups::simple_pad_data &input)
    {
        wups::simple_pad_data in{input};
        const std::uint32_t trg = in.buttons_d;

        if (trg & WUPS_CONFIG_BUTTON_B) {
            save_to_slot();
            return wups::focus_status::lose;
        }

        const int ms = max_sel_index(step_count);
        macro_script::Step &wst = steps[std::clamp(sel, 0, static_cast<int>(macro_script::max_steps) - 1)];
        const auto f = static_cast<field>(cur_field);

        if (f == field::step_nav) {
            if (trg & WUPS_CONFIG_BUTTON_LEFT)  sel = std::max(0, sel - 1);
            if (trg & WUPS_CONFIG_BUTTON_RIGHT) sel = std::min(ms, sel + 1);
        } else if (f == field::gap) {
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_LEFT))
                wst.pre_gap_ms = (wst.pre_gap_ms >= 10u) ? wst.pre_gap_ms - 10u : 0u;
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_RIGHT))
                wst.pre_gap_ms = std::min(wst.pre_gap_ms + 10u, 5000u);
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_L))
                wst.pre_gap_ms = (wst.pre_gap_ms >= 50u) ? wst.pre_gap_ms - 50u : 0u;
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_R))
                wst.pre_gap_ms = std::min(wst.pre_gap_ms + 50u, 5000u);
        } else if (f == field::hold) {
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_LEFT))
                wst.hold_ms = (wst.hold_ms > 10u) ? wst.hold_ms - 10u : 10u;
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_RIGHT))
                wst.hold_ms = std::min(wst.hold_ms + 10u, 5000u);
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_L))
                wst.hold_ms = (wst.hold_ms > 50u) ? wst.hold_ms - 50u : 10u;
            if (in.pressed_or_long_held(WUPS_CONFIG_BUTTON_R))
                wst.hold_ms = std::min(wst.hold_ms + 50u, 5000u);
        } else if (f == field::keys) {
            if (trg & WUPS_CONFIG_BUTTON_LEFT)  key_bi = (key_bi + k_btn_count - 1) % k_btn_count;
            if (trg & WUPS_CONFIG_BUTTON_RIGHT) key_bi = (key_bi + 1) % k_btn_count;
            if (trg & WUPS_CONFIG_BUTTON_A) {
                wst.mask ^= k_btn_bits[key_bi];
                clear_follow(wst);
            }
        } else if (f == field::left_stick) {
            int e = get_stick_enum(wst, false);
            if (trg & WUPS_CONFIG_BUTTON_RIGHT) e = (e + 1) % 9;
            if (trg & WUPS_CONFIG_BUTTON_LEFT)  e = (e + 8) % 9;
            set_stick_enum(wst, false, e);
            clear_follow(wst);
        } else if (f == field::right_stick) {
            int e = get_stick_enum(wst, true);
            if (trg & WUPS_CONFIG_BUTTON_RIGHT) e = (e + 1) % 9;
            if (trg & WUPS_CONFIG_BUTTON_LEFT)  e = (e + 8) % 9;
            set_stick_enum(wst, true, e);
            clear_follow(wst);
        }

        if (trg & WUPS_CONFIG_BUTTON_ZR) {
            cur_field = (cur_field + 1) % static_cast<int>(field::count);
        }
        if (trg & WUPS_CONFIG_BUTTON_ZL) {
            cur_field = (cur_field + static_cast<int>(field::count) - 1) % static_cast<int>(field::count);
        }

        if (trg & WUPS_CONFIG_BUTTON_PLUS) {
            if (sel == step_count && step_count < static_cast<int>(macro_script::max_steps)) {
                if (step_meaningful(wst)) {
                    ++step_count;
                    if (step_count < static_cast<int>(macro_script::max_steps)) {
                        steps[step_count] = macro_script::Step{};
                        steps[step_count].hold_ms = 80;
                    }
                    sel = std::min(step_count, static_cast<int>(macro_script::max_steps) - 1);
                }
            } else if (sel < step_count && step_count < static_cast<int>(macro_script::max_steps)) {
                insert_after(steps, &step_count, &sel);
            }
        }
        if (trg & WUPS_CONFIG_BUTTON_MINUS) {
            if (sel < step_count && step_count > 0) {
                erase_at(steps, &step_count, &sel);
            } else if (sel == step_count) {
                wst = macro_script::Step{};
                wst.hold_ms = 80;
            }
        }

        return wups::focus_status::keep;
    }

    action_item::action_item(int slot, kind act, const std::string &label) :
        item{label},
        slot_index{slot},
        act{act},
        display_label{label}
    {}

    std::unique_ptr<action_item>
    action_item::create(int slot, kind act, const std::string &label)
    {
        return std::make_unique<action_item>(slot, act, label);
    }

    void
    action_item::get_display(char *buf, std::size_t size) const
    {
        if (done_feedback) {
            std::snprintf(buf, size, "✓ %s", i18n::tr(i18n::Key::ActionDone));
        } else {
            std::snprintf(buf, size, CAFE_GLYPH_BTN_A " %s", display_label.c_str());
        }
    }

    void
    action_item::get_focused_display(char *buf, std::size_t size) const
    {
        get_display(buf, size);
    }

    wups::focus_status
    action_item::on_input(const wups::simple_pad_data &input)
    {
        if (input.buttons_d & WUPS_CONFIG_BUTTON_A) {
            switch (act) {
            case kind::record_here:
                cfg::request_record_slot(slot_index);
                done_feedback = true;
                break;
            case kind::set_active:
                cfg::select_active_slot(slot_index);
                done_feedback = true;
                break;
            case kind::clear:
                clear_slot(slot_index);
                done_feedback = true;
                break;
            case kind::undo_last:
                undo_slot(slot_index);
                done_feedback = true;
                break;
            }
            return wups::focus_status::lose;
        }
        if (input.buttons_d & WUPS_CONFIG_BUTTON_B) {
            return wups::focus_status::lose;
        }
        return wups::focus_status::keep;
    }

    wups::category
    make_slot_category(int slot_index)
    {
        const std::string summary = format_slot_summary(slot_index);
        char label[96];
        if (i18n::current_lang() == i18n::Lang::ZH) {
            std::snprintf(label, sizeof label, "槽位 %d  [%s]", slot_index + 1, summary.c_str());
        } else {
            std::snprintf(label, sizeof label, "Slot %d  [%s]", slot_index + 1, summary.c_str());
        }
        wups::category cat{label};

        cat.add(wups::make_item(i18n::tr(i18n::Key::SlotSummary), summary, 60));
        cat.add(wups::make_item(i18n::tr(i18n::Key::SlotPreview), format_slot_preview(slot_index), 60));
        cat.add(action_item::create(slot_index, action_item::kind::record_here,
                                    i18n::tr(i18n::Key::SlotRecordHere)));
        cat.add(action_item::create(slot_index, action_item::kind::set_active,
                                    i18n::tr(i18n::Key::SlotSetActive)));
        cat.add(graph_editor_item::create(slot_index, i18n::tr(i18n::Key::MacroTree)));
        cat.add(action_item::create(slot_index, action_item::kind::undo_last,
                                    i18n::tr(i18n::Key::MacroUndo)));
        cat.add(action_item::create(slot_index, action_item::kind::clear,
                                    i18n::tr(i18n::Key::MacroClear)));

        return cat;
    }

} // namespace macro_editor

/*
 * WUPS config: clean top-level controls, slot manager, SD sync, hotkeys & i18n.
 *
 * SPDX-License-Identifier: MIT
 */

#include <algorithm>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

#include <wupsxx/category.hpp>
#include <wupsxx/init.hpp>
#include <wupsxx/logger.hpp>
#include <wupsxx/option.hpp>
#include <wupsxx/storage.hpp>
#include <wupsxx/text_item.hpp>

#include "cfg.hpp"
#include "i18n.hpp"
#include "i18n_items.hpp"
#include "macro.hpp"
#include "macro_editor_item.hpp"
#include "macro_script.hpp"
#include "macro_sd.hpp"
#include "macro_sd_item.hpp"
#include "plugin_display.hpp"

using wups::category;
using wups::make_item;

namespace logger = wups::logger;

namespace cfg {

    WUPSXX_OPTION("plugin_enabled", bool, plugin_on, true);
    WUPSXX_OPTION("language", int, language, 1, 0, 1);
    WUPSXX_OPTION("post_menu_delay_ms", int, post_menu_delay_ms, 1500, 200, 5000);
    WUPSXX_OPTION("macro_slot_count", int, macro_slot_count, 8, 1, 8);
    WUPSXX_OPTION("macro_to_run", int, macro_to_run, 1, 1, 8);
    WUPSXX_OPTION("trigger_mode", int, trigger_mode, 2, 0, 2); // 0=hotkey, 1=menu_close, 2=both
    WUPSXX_OPTION("loop_playback", bool, loop_playback, false);

    WUPSXX_OPTION("macro_slot0", std::string, macro_slot0, "A+120,50,B+120");
    WUPSXX_OPTION("macro_slot1", std::string, macro_slot1, "");
    WUPSXX_OPTION("macro_slot2", std::string, macro_slot2, "");
    WUPSXX_OPTION("macro_slot3", std::string, macro_slot3, "");
    WUPSXX_OPTION("macro_slot4", std::string, macro_slot4, "");
    WUPSXX_OPTION("macro_slot5", std::string, macro_slot5, "");
    WUPSXX_OPTION("macro_slot6", std::string, macro_slot6, "");
    WUPSXX_OPTION("macro_slot7", std::string, macro_slot7, "");

    static bool g_record_after_menu = false;
    static std::recursive_mutex g_cfg_mutex;

    static std::string *
    slot_ptr(int i) noexcept
    {
        switch (i) {
        case 0: return &macro_slot0.value;
        case 1: return &macro_slot1.value;
        case 2: return &macro_slot2.value;
        case 3: return &macro_slot3.value;
        case 4: return &macro_slot4.value;
        case 5: return &macro_slot5.value;
        case 6: return &macro_slot6.value;
        case 7: return &macro_slot7.value;
        default: return nullptr;
        }
    }

    static wups::option<std::string> *
    slot_option(int i) noexcept
    {
        switch (i) {
        case 0: return &macro_slot0;
        case 1: return &macro_slot1;
        case 2: return &macro_slot2;
        case 3: return &macro_slot3;
        case 4: return &macro_slot4;
        case 5: return &macro_slot5;
        case 6: return &macro_slot6;
        case 7: return &macro_slot7;
        default: return nullptr;
        }
    }

    static int
    count_slot_steps(int slot)
    {
        const std::string s = get_macro_slot(slot);
        if (s.empty()) {
            return 0;
        }
        macro_script::Step tmp[macro_script::max_steps];
        std::size_t n = 0;
        macro_script::parse(s, tmp, &n);
        return static_cast<int>(n);
    }

    static void
    load_all_options()
    {
        plugin_on.load();
        language.load();
        post_menu_delay_ms.load();
        macro_slot_count.load();
        macro_to_run.load();
        trigger_mode.load();
        loop_playback.load();
        for (int i = 0; i < 8; ++i) {
            if (auto *o = slot_option(i)) {
                o->load();
            }
        }
        i18n::set_lang_from_int(language.value);
    }

    static void
    apply_runtime_from_options()
    {
        const int sel = std::clamp(macro_to_run.value, 1, 8) - 1;
        macro::set_enabled(plugin_on.value);
        macro::set_delay_ms(static_cast<std::uint32_t>(post_menu_delay_ms.value));
        macro::set_trigger_mode(trigger_mode.value);
        macro::set_loop_enabled(loop_playback.value);
        macro::set_active_slot(sel);
        macro::arm_program(armed_macro_definition());
    }

    static bool
    all_slots_empty_or_default()
    {
        if (macro_slot0.value != macro_slot0.default_value && !macro_slot0.value.empty()) {
            return false;
        }
        for (int i = 1; i < 8; ++i) {
            if (!get_macro_slot(i).empty()) {
                return false;
            }
        }
        return true;
    }

    void
    save_macro_slot(int slot, const std::string &value)
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        if (slot < 0 || slot > 7) return;
        if (auto *opt = slot_option(slot)) {
            opt->value = value;
            opt->store();
            macro_sd::export_all();
        }
    }

    void
    save_macro_slot_and_persist(int slot, const std::string &value)
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        if (slot < 0 || slot > 7) return;
        if (auto *opt = slot_option(slot)) {
            opt->value = value;
            opt->store();
            wups::save();
            macro_sd::export_all();
        }
    }

    void
    select_active_slot(int slot_zero_based) noexcept
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        macro_to_run.value = std::clamp(slot_zero_based + 1, 1, 8);
        macro_to_run.store();
        macro::set_active_slot(macro_to_run.value - 1);
    }

    void
    request_record_slot(int slot_zero_based) noexcept
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        select_active_slot(slot_zero_based);
        g_record_after_menu = true;
    }

    std::string
    armed_macro_definition()
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        const int n = std::clamp(macro_slot_count.value, 1, 8);
        const int sel = std::clamp(macro_to_run.value, 1, n);
        if (auto *p = slot_ptr(sel - 1)) {
            return *p;
        }
        return {};
    }

    int get_post_menu_delay_ms() noexcept { return post_menu_delay_ms.value; }
    int get_macro_slot_count() noexcept { return macro_slot_count.value; }
    int get_macro_to_run() noexcept { return macro_to_run.value; }
    bool get_plugin_enabled() noexcept { return plugin_on.value; }
    int get_language() noexcept { return language.value; }
    int get_trigger_mode() noexcept { return trigger_mode.value; }
    bool get_loop_playback() noexcept { return loop_playback.value; }

    std::string
    get_macro_slot(int slot)
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        if (auto *p = slot_ptr(slot)) return *p;
        return {};
    }

    void set_post_menu_delay_ms(int v) noexcept { post_menu_delay_ms.value = std::clamp(v, 200, 5000); }
    void set_macro_slot_count(int v) noexcept { macro_slot_count.value = std::clamp(v, 1, 8); }
    void set_macro_to_run(int v) noexcept { macro_to_run.value = std::clamp(v, 1, 8); }
    void set_plugin_enabled(bool v) noexcept { plugin_on.value = v; }
    void set_language(int v) noexcept {
        language.value = (v != 0) ? 1 : 0;
        i18n::set_lang_from_int(language.value);
    }
    void set_trigger_mode(int v) noexcept { trigger_mode.value = std::clamp(v, 0, 2); }
    void set_loop_playback(bool v) noexcept { loop_playback.value = v; }

    void
    set_macro_slot(int slot, const std::string &value)
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        if (auto *p = slot_ptr(slot)) *p = value;
    }

    void
    persist_all()
    {
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        plugin_on.store();
        language.store();
        post_menu_delay_ms.store();
        macro_slot_count.store();
        macro_to_run.store();
        trigger_mode.store();
        loop_playback.store();
        for (int i = 0; i < 8; ++i) {
            if (auto *o = slot_option(i)) o->store();
        }
        wups::save();
        apply_runtime_from_options();
    }

    static std::string
    slot_picker_label(int one_based)
    {
        const int idx = std::clamp(one_based, 1, 8) - 1;
        const int steps = count_slot_steps(idx);
        char buf[64];
        if (i18n::current_lang() == i18n::Lang::ZH) {
            if (steps > 0) {
                std::snprintf(buf, sizeof(buf), "槽位 %d (%d步)", one_based, steps);
            } else {
                std::snprintf(buf, sizeof(buf), "槽位 %d (空)", one_based);
            }
        } else {
            if (steps > 0) {
                std::snprintf(buf, sizeof(buf), "Slot %d (%d steps)", one_based, steps);
            } else {
                std::snprintf(buf, sizeof(buf), "Slot %d (empty)", one_based);
            }
        }
        return buf;
    }

    static std::string
    trigger_mode_label(int mode)
    {
        switch (mode) {
        case 0: return i18n::tr(i18n::Key::TriggerHotkey);
        case 1: return i18n::tr(i18n::Key::TriggerMenuClose);
        default: return i18n::tr(i18n::Key::TriggerBoth);
        }
    }

    static void
    menu_open(category &root)
    {
        macro::disarm();
        macro::set_injection_suspended(true);
        logger::initialize();
        std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
        try {
            wups::reload();
            load_all_options();
        } catch (const std::exception &e) {
            logger::printf("menu_open: %s\n", e.what());
        }

        // Top-level quick controls (no redundant outer wrapper category)
        root.add(i18n_items::make_bool(plugin_on, i18n::tr(i18n::Key::OptPluginEnabled)));
        root.add(i18n_items::make_enum(macro_to_run, i18n::tr(i18n::Key::OptMacroToRun), slot_picker_label));
        root.add(i18n_items::make_enum(trigger_mode, i18n::tr(i18n::Key::TriggerMode), trigger_mode_label));
        root.add(i18n_items::make_bool_labels(loop_playback,
                                              i18n::tr(i18n::Key::OptLoop),
                                              i18n::tr(i18n::Key::LoopRepeat),
                                              i18n::tr(i18n::Key::LoopOnce)));
        root.add(i18n_items::make_bool_var(g_record_after_menu,
                                           false,
                                           i18n::tr(i18n::Key::OptRecAfterMenu),
                                           i18n::tr(i18n::Key::RecArmed),
                                           i18n::tr(i18n::Key::Off)));
        root.add(i18n_items::make_int(post_menu_delay_ms, i18n::tr(i18n::Key::OptDelay), 50, 200));

        // Submenu 1: Macro Slots
        category slots_cat{i18n::tr(i18n::Key::SlotSection)};
        const int nslots = std::clamp(macro_slot_count.value, 1, 8);
        for (int i = 0; i < nslots; ++i) {
            slots_cat.add(macro_editor::make_slot_category(i));
        }
        root.add(std::move(slots_cat));

        // Submenu 2: SD sync & slot count
        category sd_cat{i18n::tr(i18n::Key::SdSection)};
        sd_cat.add(i18n_items::make_int(macro_slot_count, i18n::tr(i18n::Key::OptSlotCount), 1, 1));
        sd_cat.add(macro_sd_item::create_export());
        sd_cat.add(macro_sd_item::create_import());
        sd_cat.add(make_item(i18n::tr(i18n::Key::HelpSdPath), i18n::tr(i18n::Key::HelpSdPathBody), 60));
        root.add(std::move(sd_cat));

        // Submenu 3: Hotkeys, help & language
        category help_cat{i18n::tr(i18n::Key::HelpSection)};
        help_cat.add(i18n_items::make_language(language, i18n::tr(i18n::Key::OptLanguage)));
        help_cat.add(make_item(i18n::tr(i18n::Key::HelpHotkeys), i18n::tr(i18n::Key::HelpHotkeysBody), 60));
        help_cat.add(make_item(i18n::tr(i18n::Key::HelpEdit), i18n::tr(i18n::Key::HelpEditBody), 60));
        help_cat.add(make_item(i18n::tr(i18n::Key::HelpFormat), i18n::tr(i18n::Key::HelpFormatBody), 60));
        help_cat.add(make_item(i18n::tr(i18n::Key::HelpAfterClose), i18n::tr(i18n::Key::HelpAfterCloseBody), 60));
        root.add(std::move(help_cat));
    }

    static void
    menu_close()
    {
        logger::guard guard;
        logger::finalize();
        bool want_record = false;
        bool enabled = false;
        int slot = 0;
        int tmode = 0;
        {
            std::lock_guard<std::recursive_mutex> lock(g_cfg_mutex);
            try {
                i18n::set_lang_from_int(language.value);
                want_record = g_record_after_menu;
                g_record_after_menu = false;
                persist_all();
            } catch (const std::exception &e) {
                logger::printf("menu_close save: %s\n", e.what());
            }
            enabled = plugin_on.value;
            slot = std::clamp(macro_to_run.value, 1, 8) - 1;
            tmode = trigger_mode.value;
        }

        if (!enabled) {
            macro::disarm();
        } else if (want_record) {
            macro::arm_record_after_menu_close(slot);
        } else if (tmode == 1 || tmode == 2) {
            macro::arm_after_menu_close();
        } else {
            macro::disarm();
        }
        macro::set_injection_suspended(false);
    }

    void
    init() noexcept
    {
        try {
            wups::init(plugin_display::name, menu_open, menu_close);
            load_all_options();
            // Auto-import once on fresh install if SD bank exists
            if (all_slots_empty_or_default()) {
                macro_sd::import_all();
                load_all_options();
            }
            apply_runtime_from_options();
        } catch (const std::exception &e) {
            logger::printf("cfg::init: %s\n", e.what());
        }
    }

    std::uint32_t
    delay_ms() noexcept
    {
        return macro::delay_ms();
    }

} // namespace cfg

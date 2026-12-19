/*
 * SPDX-License-Identifier: MIT
 */

#include <cstdio>
#include <optional>
#include <utility>

#include <wupsxx/cafe_glyphs.h>
#include <wupsxx/item.hpp>
#include <wupsxx/option.hpp>

#include "i18n.hpp"
#include "i18n_items.hpp"

namespace {

    template<typename T>
    class labeled_var_item : public wups::item {

    protected:
        T &variable;
        const T default_value;
        std::optional<T> old_value;

        labeled_var_item(const std::string &label, T &var, T def_val) :
            item{label},
            variable{var},
            default_value{def_val}
        {}

        labeled_var_item(const std::string &label, wups::option<T> &opt) :
            item{label},
            variable{opt.value},
            default_value{opt.default_value}
        {}

        bool
        on_focus_request(bool) const override
        {
            return true;
        }

        void
        on_focus_changed() override
        {
            if (has_focus()) {
                old_value = variable;
            } else if (old_value.has_value() && variable != *old_value) {
                old_value.reset();
            }
        }

        void
        restore_default() override
        {
            variable = default_value;
        }

        wups::focus_status
        on_input(const wups::simple_pad_data &input) override
        {
            if (input.buttons_d & WUPS_CONFIG_BUTTON_B) {
                return wups::focus_status::lose;
            }
            return wups::focus_status::keep;
        }
    };

    class translated_bool_item : public labeled_var_item<bool> {

        std::string on_label;
        std::string off_label;

    public:
        translated_bool_item(const char *label, bool &var, bool def_val, const char *on_txt, const char *off_txt) :
            labeled_var_item{label, var, def_val},
            on_label{on_txt},
            off_label{off_txt}
        {}

        void
        get_display(char *buf, std::size_t size) const override
        {
            std::snprintf(buf, size, "%s", variable ? on_label.c_str() : off_label.c_str());
        }

        void
        get_focused_display(char *buf, std::size_t size) const override
        {
            const char *left  = variable ? CAFE_GLYPH_BTN_LEFT : CAFE_GLYPH_BTN_DPAD;
            const char *right = variable ? CAFE_GLYPH_BTN_DPAD : CAFE_GLYPH_BTN_RIGHT;
            const char *str   = variable ? on_label.c_str() : off_label.c_str();
            std::snprintf(buf, size, "%s %s %s", left, str, right);
        }

        wups::focus_status
        on_input(const wups::simple_pad_data &input) override
        {
            if (variable) {
                if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_LEFT)) {
                    variable = false;
                }
            } else if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_RIGHT)) {
                variable = true;
            }
            if (input.buttons_d & WUPS_CONFIG_BUTTON_A) {
                variable = !variable;
            }
            return labeled_var_item::on_input(input);
        }
    };

    class translated_int_item : public labeled_var_item<int> {

        const int min_value;
        const int max_value;
        const int slow_step;
        const int fast_step;

    public:
        translated_int_item(const char *label, wups::option<int> &opt, int slow, int fast) :
            labeled_var_item{label, opt},
            min_value{opt.min_value},
            max_value{opt.max_value},
            slow_step{slow},
            fast_step{fast}
        {}

        void
        get_display(char *buf, std::size_t size) const override
        {
            std::snprintf(buf, size, "%d", variable);
        }

        void
        get_focused_display(char *buf, std::size_t size) const override
        {
            const char *slow_left  = (variable > min_value) ? (CAFE_GLYPH_BTN_LEFT " ") : "";
            const char *slow_right = (variable < max_value) ? (" " CAFE_GLYPH_BTN_RIGHT) : "";
            const char *fast_left  = (variable > min_value) ? CAFE_GLYPH_BTN_L : "";
            const char *fast_right = (variable < max_value) ? CAFE_GLYPH_BTN_R : "";
            std::snprintf(buf, size, "%s%s%d%s%s", fast_left, slow_left, variable, slow_right, fast_right);
        }

        wups::focus_status
        on_input(const wups::simple_pad_data &input) override
        {
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_LEFT)) {
                variable -= slow_step;
            }
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_RIGHT)) {
                variable += slow_step;
            }
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_L)) {
                variable -= fast_step;
            }
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_R)) {
                variable += fast_step;
            }
            if (variable < min_value) variable = min_value;
            if (variable > max_value) variable = max_value;
            return labeled_var_item::on_input(input);
        }
    };

    class enum_picker_item : public labeled_var_item<int> {

        const int min_value;
        const int max_value;
        std::function<std::string(int)> label_fn;

    public:
        enum_picker_item(const char *label, wups::option<int> &opt, std::function<std::string(int)> fn) :
            labeled_var_item{label, opt},
            min_value{opt.min_value},
            max_value{opt.max_value},
            label_fn{std::move(fn)}
        {}

        void
        get_display(char *buf, std::size_t size) const override
        {
            const std::string txt = label_fn ? label_fn(variable) : std::to_string(variable);
            std::snprintf(buf, size, "%s", txt.c_str());
        }

        void
        get_focused_display(char *buf, std::size_t size) const override
        {
            const std::string txt = label_fn ? label_fn(variable) : std::to_string(variable);
            const char *left  = (variable > min_value) ? (CAFE_GLYPH_BTN_LEFT " ") : "  ";
            const char *right = (variable < max_value) ? (" " CAFE_GLYPH_BTN_RIGHT) : "  ";
            std::snprintf(buf, size, "%s%s%s", left, txt.c_str(), right);
        }

        wups::focus_status
        on_input(const wups::simple_pad_data &input) override
        {
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_LEFT) && variable > min_value) {
                --variable;
            }
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_RIGHT) && variable < max_value) {
                ++variable;
            }
            return labeled_var_item::on_input(input);
        }
    };

    class language_picker_item : public labeled_var_item<int> {

    public:
        language_picker_item(const char *label, wups::option<int> &opt) :
            labeled_var_item{label, opt}
        {}

        void
        get_display(char *buf, std::size_t size) const override
        {
            const i18n::Lang lang = (variable != 0) ? i18n::Lang::ZH : i18n::Lang::EN;
            std::snprintf(buf, size, "%s", i18n::language_name(lang));
        }

        void
        get_focused_display(char *buf, std::size_t size) const override
        {
            const i18n::Lang lang = (variable != 0) ? i18n::Lang::ZH : i18n::Lang::EN;
            std::snprintf(buf, size,
                          CAFE_GLYPH_BTN_LEFT " %s " CAFE_GLYPH_BTN_RIGHT,
                          i18n::language_name(lang));
        }

        wups::focus_status
        on_input(const wups::simple_pad_data &input) override
        {
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_LEFT) && variable > 0) {
                --variable;
            }
            if (input.pressed_or_long_held(WUPS_CONFIG_BUTTON_RIGHT) && variable < 1) {
                ++variable;
            }
            i18n::set_lang_from_int(variable);
            return labeled_var_item::on_input(input);
        }
    };

} // namespace


namespace i18n_items {

    std::unique_ptr<wups::item>
    make_bool(wups::option<bool> &opt, const char *label)
    {
        return std::make_unique<translated_bool_item>(
            label, opt.value, opt.default_value,
            i18n::tr(i18n::Key::On), i18n::tr(i18n::Key::Off));
    }

    std::unique_ptr<wups::item>
    make_bool_labels(wups::option<bool> &opt, const char *label, const char *on_text, const char *off_text)
    {
        return std::make_unique<translated_bool_item>(label, opt.value, opt.default_value, on_text, off_text);
    }

    std::unique_ptr<wups::item>
    make_bool_var(bool &var, bool default_val, const char *label, const char *on_text, const char *off_text)
    {
        return std::make_unique<translated_bool_item>(label, var, default_val, on_text, off_text);
    }

    std::unique_ptr<wups::item>
    make_int(wups::option<int> &opt, const char *label, int slow_step, int fast_step)
    {
        return std::make_unique<translated_int_item>(label, opt, slow_step, fast_step);
    }

    std::unique_ptr<wups::item>
    make_enum(wups::option<int> &opt, const char *label, std::function<std::string(int)> label_fn)
    {
        return std::make_unique<enum_picker_item>(label, opt, std::move(label_fn));
    }

    std::unique_ptr<wups::item>
    make_language(wups::option<int> &opt, const char *label)
    {
        return std::make_unique<language_picker_item>(label, opt);
    }

} // namespace i18n_items

/*
 * SPDX-License-Identifier: MIT
 */

#include <cstddef>

#include "i18n.hpp"

namespace {

    i18n::Lang g_lang = i18n::Lang::ZH;

    struct Row {
        const char *en;
        const char *zh;
    };

    constexpr Row k_table[] = {
        {"GamePad Macro", "手柄宏"},
        {"Plugin enabled", "插件总开关"},
        {"Language", "界面语言"},
        {"English", "English"},
        {"Chinese", "中文"},
        {"On", "开启"},
        {"Off", "关闭"},
        {"Delay after menu close (ms)", "关菜单后延迟 (ms)"},
        {"Active slot count (1-8)", "显示槽位数量 (1-8)"},
        {"Active slot (play/record)", "当前槽位 (执行/录制)"},
        {"Trigger mode", "触发方式"},
        {"Hotkey only (L+R++)", "仅快捷键 (L+R++)"},
        {"Menu close only", "仅关菜单后自动执行"},
        {"Hotkey + Menu close", "快捷键 + 关菜单自动执行"},
        {"Loop playback", "循环执行"},
        {"Run once", "单次执行"},
        {"Repeat until stop", "循环直到停止"},
        {"Record on menu close", "关菜单后自动录制"},
        {"Armed! Press B to start", "已就绪，按 B 关闭菜单即开始录制"},
        {"Macro slots (1-8)", "宏槽位管理与编辑"},
        {"SD sync & slot count", "SD 卡同步与槽位设置"},
        {"Hotkeys, help & language", "快捷键说明与语言"},
        {"Record into this slot", "关菜单后录制到此槽位"},
        {"Set as active slot", "设为当前执行槽位"},
        {"Summary", "脚本摘要"},
        {"Preview", "动作预览"},
        {"(empty slot)", "(空槽位)"},
        {"Done", "已完成"},
        {"Macro %d", "槽位 %d"},
        {"Step editor", "可视化步骤编辑"},
        {"Macro step editor", "步骤编辑器"},
        {"ZR:field +/-:add/del B:save", "ZR:切项 +/-:增删 B:保存"},
        {"Field", "当前项"},
        {"ZR:next", "ZR:下项"},
        {"Clear this slot", "清空此槽位"},
        {"Undo last step", "撤销最后一步"},
        {"Step", "步骤"},
        {"Gap", "间隔"},
        {"Hold", "按住"},
        {"Keys", "按键"},
        {"L-Stick", "左摇杆"},
        {"R-Stick", "右摇杆"},
        {"(empty)", "(空)"},
        {"In-game hotkeys", "游戏内快捷键"},
        {"L+R+- : Record/Save | L+R++ : Play/Stop | L+R+B : Emergency Stop",
         "L+R+-: 开始/停止并保存录制 | L+R++: 播放/停止宏 | L+R+B: 紧急停止"},
        {"Script format", "脚本格式"},
        {"A+120=hold 120ms, 50=gap. Keys: A B X Y L R 1(ZL) 2(ZR) P(+) M(-) H ^ v < >",
         "A+120=按住120ms, 50=间隔。按键: A B X Y L R 1(ZL) 2(ZR) P(+) M(-) H ^ v < >"},
        {"Editor controls", "编辑器操作"},
        {"L/R adjusts value or selects key. A toggles key. ZR switches field. +/- add/del step. B saves.",
         "L/R 增减数值或选键，A 开关按键，ZR 切换编辑项，+/- 增删步骤，B 自动保存退出。"},
        {"After menu close", "关闭菜单后"},
        {"In Menu-close/Both mode, closing the menu runs the active slot once after delay.",
         "在“关菜单自动执行”模式下，按 B 关闭菜单并等待设定延迟后自动执行当前槽位。"},
        {"SD card path", "SD 卡路径"},
        {"sd:/wiiu/gamepad_macro/macros.ini + macro1.txt..macro8.txt",
         "sd:/wiiu/gamepad_macro/macros.ini 及 macro1.txt..macro8.txt"},
        {"Export all to SD", "导出全部宏到 SD 卡"},
        {"Import all from SD", "从 SD 卡导入全部宏"},
        {"Exporting...", "正在导出..."},
        {"Importing...", "正在导入..."},
        {"Exported to SD", "已导出到 SD 卡"},
        {"Imported from SD", "已从 SD 卡导入"},
        {"Export failed", "导出失败"},
        {"Import failed", "导入失败"},
        {"Press A to edit steps", "按 A 进入编辑"},
        {"Press A to edit steps", "按 A 进入编辑"},
        {"Back", "返回"},
    };

    static_assert(sizeof(k_table) / sizeof(k_table[0]) == static_cast<std::size_t>(i18n::Key::Count));

} // namespace


namespace i18n {

    void
    set_lang(Lang lang)
        noexcept
    {
        g_lang = lang;
    }


    Lang
    current_lang()
        noexcept
    {
        return g_lang;
    }


    void
    set_lang_from_int(int v)
        noexcept
    {
        g_lang = (v != 0) ? Lang::ZH : Lang::EN;
    }


    const char *
    tr(Key key)
        noexcept
    {
        const auto idx = static_cast<std::size_t>(key);
        if (idx >= static_cast<std::size_t>(Key::Count)) {
            return "?";
        }
        return (g_lang == Lang::ZH) ? k_table[idx].zh : k_table[idx].en;
    }


    const char *
    language_name(Lang lang)
        noexcept
    {
        return (lang == Lang::ZH) ? k_table[static_cast<std::size_t>(Key::LangChinese)].zh
                                  : k_table[static_cast<std::size_t>(Key::LangEnglish)].en;
    }

} // namespace i18n

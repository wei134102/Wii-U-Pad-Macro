/*
 * GamePad Macro — WUPS plugin (Aroma).
 *
 * SPDX-License-Identifier: MIT
 */

#include <wups.h>

#include <wupsxx/logger.hpp>

#include "cfg.hpp"
#include "macro.hpp"
#include "plugin_display.hpp"


WUPS_PLUGIN_NAME("GamePad Macro 手柄宏");
WUPS_PLUGIN_VERSION(PLUGIN_VERSION);
WUPS_PLUGIN_DESCRIPTION(
    "GamePad 宏录制与回放：实机录制、快捷键触发、循环执行、步骤编辑与 SD 同步");
WUPS_PLUGIN_AUTHOR("wei134102 (based on hid_to_vpad hook pattern)");
WUPS_PLUGIN_LICENSE("MIT");

WUPS_USE_WUT_DEVOPTAB();
WUPS_USE_STORAGE("GamePad_Macro_Demo");


INITIALIZE_PLUGIN()
{
    wups::logger::set_prefix(plugin_display::name);
    wups::logger::guard guard;
    macro::init_notifications();
    cfg::init();
}


ON_APPLICATION_START()
{
    macro::on_app_start();
}


ON_ACQUIRED_FOREGROUND()
{
    macro::on_acquired_foreground();
}


ON_RELEASE_FOREGROUND()
{
    macro::on_release_foreground();
}


ON_APPLICATION_ENDS()
{
    macro::on_app_ends();
}


DEINITIALIZE_PLUGIN()
{
    macro::on_app_ends();
    macro::deinit_notifications();
}

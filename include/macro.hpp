/*
 * GamePad macro: playback, live recording, hotkeys & HUD notifications.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <vpad/input.h>

namespace macro {

    void
    init_notifications()
        noexcept;

    void
    deinit_notifications()
        noexcept;

    void
    on_app_start()
        noexcept;

    void
    on_acquired_foreground()
        noexcept;

    void
    on_release_foreground()
        noexcept;

    void
    on_app_ends()
        noexcept;

    void
    set_delay_ms(std::uint32_t ms)
        noexcept;

    void
    set_enabled(bool enabled)
        noexcept;

    /** 0 = hotkey only, 1 = menu close only, 2 = both */
    void
    set_trigger_mode(int mode)
        noexcept;

    void
    set_loop_enabled(bool loop)
        noexcept;

    void
    set_active_slot(int slot_zero_based)
        noexcept;

    std::uint32_t
    delay_ms()
        noexcept;

    bool
    is_recording()
        noexcept;

    bool
    is_playing()
        noexcept;

    /** While true, on_vpad_read does not modify buffers or trigger hotkeys. */
    void
    set_injection_suspended(bool suspended)
        noexcept;

    /** Load steps from UTF-8 script (comma format). Safe to call from menu/worker thread. */
    void
    arm_program(const char *utf8, std::size_t len)
        noexcept;

    inline void
    arm_program(const std::string &s)
        noexcept
    {
        arm_program(s.data(), s.size());
    }

    /** Call from WUPS menu_close after saving options (for menu-close / both modes). */
    void
    arm_after_menu_close()
        noexcept;

    /** Start recording countdown into slot_zero_based after menu closes. */
    void
    arm_record_after_menu_close(int slot_zero_based)
        noexcept;

    /** Cancel pending playback, loop, or recording immediately. */
    void
    disarm()
        noexcept;

    void
    on_vpad_read(VPADChan chan,
                 VPADStatus *buffers,
                 std::int32_t read_count,
                 VPADReadError *out_error)
        noexcept;

} // namespace macro

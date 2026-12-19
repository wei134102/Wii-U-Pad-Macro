/*
 * Macro playback, live recording, hotkeys & dynamic HUD inside hooked VPADRead.
 *
 * SPDX-License-Identifier: MIT
 */

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <coreinit/spinlock.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <notifications/notifications.h>
#include <vpad/input.h>

#include "cfg.hpp"
#include "macro.hpp"
#include "macro_script.hpp"

namespace {

    constexpr std::uint32_t kDefaultDelayMs = 1500;
    constexpr std::uint32_t kLoopGapMs      = 120;

    constexpr std::uint32_t kRecordableMask =
        VPAD_BUTTON_A | VPAD_BUTTON_B | VPAD_BUTTON_X | VPAD_BUTTON_Y |
        VPAD_BUTTON_LEFT | VPAD_BUTTON_RIGHT | VPAD_BUTTON_UP | VPAD_BUTTON_DOWN |
        VPAD_BUTTON_ZL | VPAD_BUTTON_ZR | VPAD_BUTTON_L | VPAD_BUTTON_R |
        VPAD_BUTTON_PLUS | VPAD_BUTTON_MINUS;

    constexpr std::uint32_t kHotkeyRecord = VPAD_BUTTON_L | VPAD_BUTTON_R | VPAD_BUTTON_MINUS;
    constexpr std::uint32_t kHotkeyPlay   = VPAD_BUTTON_L | VPAD_BUTTON_R | VPAD_BUTTON_PLUS;
    constexpr std::uint32_t kHotkeyStop   = VPAD_BUTTON_L | VPAD_BUTTON_R | VPAD_BUTTON_B;

    enum RecState : int {
        REC_IDLE = 0,
        REC_COUNTDOWN = 1,
        REC_WAIT_RELEASE = 2,
        REC_ACTIVE = 3,
    };

    enum HudMode : int {
        HUD_NONE = 0,
        HUD_REC_COUNTDOWN = 1,
        HUD_REC_WAIT_REL = 2,
        HUD_REC_ACTIVE = 3,
        HUD_PLAY_COUNTDOWN = 4,
        HUD_PLAY_ACTIVE = 5,
    };

    enum ToastKind : int {
        TOAST_NONE = 0,
        TOAST_SAVED = 1,
        TOAST_SAVED_EMPTY = 2,
        TOAST_PLAY_DONE = 3,
        TOAST_STOPPED = 4,
        TOAST_NO_STEPS = 5,
    };

    // Configuration
    volatile std::uint32_t g_delay_ms = kDefaultDelayMs;
    volatile bool g_injection_suspended = false;
    volatile bool g_enabled = true;
    volatile int g_trigger_mode = 2; // 0=hotkey, 1=menu_close, 2=both
    volatile bool g_loop_enabled = false;
    volatile int g_active_slot = 0;

    // Playback state
    macro_script::Step g_steps[macro_script::max_steps];
    volatile int g_step_count = 0;
    volatile int g_play = 0; // 0=idle, 1=countdown, 2=running
    volatile int g_step_idx = 0;
    volatile int g_sub = 0;
    volatile int g_loop_count = 0;
    volatile std::uint64_t g_phase_start = 0;
    volatile std::uint64_t g_arm_deadline = 0;

    // Recording state
    volatile int g_rec_state = REC_IDLE;
    volatile int g_rec_slot = 0;
    volatile std::uint64_t g_rec_deadline = 0;
    macro_script::Step g_rec_steps[macro_script::max_steps];
    volatile int g_rec_count = 0;
    bool g_rec_holding = false;
    std::uint32_t g_rec_cur_mask = 0;
    float g_rec_cur_lx = 0.f, g_rec_cur_ly = 0.f;
    float g_rec_cur_rx = 0.f, g_rec_cur_ry = 0.f;
    std::uint64_t g_rec_hold_start = 0;
    std::uint64_t g_rec_idle_start = 0;
    bool g_rec_has_idle_start = false;

    // Hotkey edge latches
    bool g_hk_rec_latched = false;
    bool g_hk_play_latched = false;
    bool g_hk_stop_latched = false;

    // Async save mailbox (VPADRead -> worker thread)
    OSSpinLock g_save_lock = {};
    bool g_save_lock_ready = false;
    macro_script::Step g_save_steps[macro_script::max_steps];
    int g_save_count = 0;
    int g_save_slot = 0;
    std::atomic<bool> g_save_pending{false};

    // Toast notification mailbox
    std::atomic<int> g_toast_kind{TOAST_NONE};
    std::atomic<int> g_toast_slot{0};
    std::atomic<int> g_toast_steps{0};

    // Notification & worker lifecycle
    std::atomic<bool> g_notif_ready{false};
    std::atomic<bool> g_app_active{false};
    std::atomic<bool> g_worker_stop{false};
    std::thread g_worker;

    inline std::uint64_t
    monotonic_now() noexcept
    {
        return static_cast<std::uint64_t>(OSGetSystemTime());
    }

    inline std::uint64_t
    elapsed_ticks(std::uint64_t now, std::uint64_t start) noexcept
    {
        return (now >= start) ? (now - start) : 0ULL;
    }

    inline std::uint64_t
    ms_to_ticks(std::uint32_t ms) noexcept
    {
        return OSMillisecondsToTicks(ms);
    }

    inline std::uint32_t
    ticks_to_ms(std::uint64_t ticks) noexcept
    {
        return static_cast<std::uint32_t>(OSTicksToMilliseconds(ticks));
    }

    inline float
    quantize_axis(float v) noexcept
    {
        if (v > 0.5f) return 1.f;
        if (v < -0.5f) return -1.f;
        return 0.f;
    }

    inline void
    ensure_save_lock() noexcept
    {
        if (!g_save_lock_ready) {
            OSInitSpinLock(&g_save_lock);
            g_save_lock_ready = true;
        }
    }

    inline void
    post_toast(ToastKind kind, int slot = 0, int steps = 0) noexcept
    {
        g_toast_slot.store(slot, std::memory_order_relaxed);
        g_toast_steps.store(steps, std::memory_order_relaxed);
        g_toast_kind.store(static_cast<int>(kind), std::memory_order_release);
    }

    inline std::uint32_t
    clamp_ms(std::uint32_t v, std::uint32_t lo, std::uint32_t hi) noexcept
    {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }

    void
    apply_step_stick(VPADStatus &s, const macro_script::Step &st) noexcept
    {
        if (st.left_x != 0.f || st.left_y != 0.f) {
            s.leftStick.x = st.left_x;
            s.leftStick.y = st.left_y;
            if (st.left_y > 0.5f) s.hold |= VPAD_STICK_L_EMULATION_UP;
            if (st.left_y < -0.5f) s.hold |= VPAD_STICK_L_EMULATION_DOWN;
            if (st.left_x < -0.5f) s.hold |= VPAD_STICK_L_EMULATION_LEFT;
            if (st.left_x > 0.5f) s.hold |= VPAD_STICK_L_EMULATION_RIGHT;
        }
        if (st.right_x != 0.f || st.right_y != 0.f) {
            s.rightStick.x = st.right_x;
            s.rightStick.y = st.right_y;
            if (st.right_y > 0.5f) s.hold |= VPAD_STICK_R_EMULATION_UP;
            if (st.right_y < -0.5f) s.hold |= VPAD_STICK_R_EMULATION_DOWN;
            if (st.right_x < -0.5f) s.hold |= VPAD_STICK_R_EMULATION_LEFT;
            if (st.right_x > 0.5f) s.hold |= VPAD_STICK_R_EMULATION_RIGHT;
        }
    }

    void
    release_step_stick(VPADStatus &s, const macro_script::Step &st) noexcept
    {
        if (st.left_x != 0.f || st.left_y != 0.f) {
            s.leftStick.x = 0.f;
            s.leftStick.y = 0.f;
            s.release |= VPAD_STICK_L_EMULATION_UP | VPAD_STICK_L_EMULATION_DOWN
                         | VPAD_STICK_L_EMULATION_LEFT | VPAD_STICK_L_EMULATION_RIGHT;
        }
        if (st.right_x != 0.f || st.right_y != 0.f) {
            s.rightStick.x = 0.f;
            s.rightStick.y = 0.f;
            s.release |= VPAD_STICK_R_EMULATION_UP | VPAD_STICK_R_EMULATION_DOWN
                         | VPAD_STICK_R_EMULATION_LEFT | VPAD_STICK_R_EMULATION_RIGHT;
        }
    }

    inline float
    pick_stick(float primary, float follow) noexcept
    {
        return (follow > 0.5f || follow < -0.5f) ? follow : primary;
    }

    void
    apply_merged_sticks(VPADStatus &s, const macro_script::Step &st) noexcept
    {
        macro_script::Step tmp{};
        tmp.left_x  = pick_stick(st.left_x, st.follow_left_x);
        tmp.left_y  = pick_stick(st.left_y, st.follow_left_y);
        tmp.right_x = pick_stick(st.right_x, st.follow_right_x);
        tmp.right_y = pick_stick(st.right_y, st.follow_right_y);
        apply_step_stick(s, tmp);
    }

    void
    release_combined_sticks(VPADStatus &s, const macro_script::Step &st) noexcept
    {
        const bool l = st.left_x != 0.f || st.left_y != 0.f
                       || st.follow_left_x != 0.f || st.follow_left_y != 0.f;
        const bool r = st.right_x != 0.f || st.right_y != 0.f
                       || st.follow_right_x != 0.f || st.follow_right_y != 0.f;
        if (l) {
            s.leftStick.x = 0.f;
            s.leftStick.y = 0.f;
            s.release |= VPAD_STICK_L_EMULATION_UP | VPAD_STICK_L_EMULATION_DOWN
                         | VPAD_STICK_L_EMULATION_LEFT | VPAD_STICK_L_EMULATION_RIGHT;
        }
        if (r) {
            s.rightStick.x = 0.f;
            s.rightStick.y = 0.f;
            s.release |= VPAD_STICK_R_EMULATION_UP | VPAD_STICK_R_EMULATION_DOWN
                         | VPAD_STICK_R_EMULATION_LEFT | VPAD_STICK_R_EMULATION_RIGHT;
        }
    }

    void
    rec_commit_step(std::uint64_t now) noexcept
    {
        if (!g_rec_holding) {
            return;
        }
        const int idx = g_rec_count;
        if (idx >= static_cast<int>(macro_script::max_steps)) {
            g_rec_holding = false;
            return;
        }

        macro_script::Step st{};
        if (idx == 0 || !g_rec_has_idle_start) {
            st.pre_gap_ms = 0;
        } else {
            const std::uint32_t gap = ticks_to_ms(elapsed_ticks(g_rec_hold_start, g_rec_idle_start));
            st.pre_gap_ms = clamp_ms(gap, 0u, 5000u);
        }
        st.mask    = g_rec_cur_mask;
        st.left_x  = g_rec_cur_lx;
        st.left_y  = g_rec_cur_ly;
        st.right_x = g_rec_cur_rx;
        st.right_y = g_rec_cur_ry;
        const std::uint32_t hold = ticks_to_ms(elapsed_ticks(now, g_rec_hold_start));
        st.hold_ms = clamp_ms(hold, 16u, 5000u);

        g_rec_steps[idx] = st;
        g_rec_count      = idx + 1;
        g_rec_holding    = false;
        g_rec_idle_start = now;
        g_rec_has_idle_start = true;
    }

    void
    rec_finish_and_queue_save(std::uint64_t now, bool strip_stop_hotkey) noexcept
    {
        rec_commit_step(now);

        int count = g_rec_count;
        if (strip_stop_hotkey && count > 0) {
            // Remove trailing partial step caused by pressing L+R+- to stop
            const macro_script::Step &tail = g_rec_steps[count - 1];
            const bool no_sticks = (tail.left_x == 0.f && tail.left_y == 0.f &&
                                    tail.right_x == 0.f && tail.right_y == 0.f);
            if (no_sticks && tail.hold_ms < 300u && (tail.mask & ~kHotkeyRecord) == 0u) {
                --count;
            }
        }

        const int slot = g_rec_slot;
        __sync_synchronize();
        g_rec_state = REC_IDLE;
        g_rec_count = 0;
        g_rec_holding = false;
        g_rec_has_idle_start = false;
        __sync_synchronize();

        if (count <= 0) {
            post_toast(TOAST_SAVED_EMPTY, slot, 0);
            return;
        }

        ensure_save_lock();
        OSAcquireSpinLock(&g_save_lock);
        for (int i = 0; i < count; ++i) {
            g_save_steps[i] = g_rec_steps[i];
        }
        g_save_count = count;
        g_save_slot  = slot;
        OSReleaseSpinLock(&g_save_lock);
        g_save_pending.store(true, std::memory_order_release);
    }

    void
    rec_start_now(int slot, std::uint64_t now, bool wait_release) noexcept
    {
        __sync_synchronize();
        g_play = 0;
        g_rec_slot = std::clamp(slot, 0, 7);
        g_rec_count = 0;
        g_rec_holding = false;
        g_rec_has_idle_start = false;
        g_rec_cur_mask = 0;
        g_rec_cur_lx = g_rec_cur_ly = g_rec_cur_rx = g_rec_cur_ry = 0.f;
        g_rec_deadline = now;
        g_rec_state = wait_release ? REC_WAIT_RELEASE : REC_ACTIVE;
        __sync_synchronize();
    }

    void
    hud_worker_loop()
    {
        NotificationModuleHandle activeHandle = 0;
        int lastHudMode = HUD_NONE;
        char lastText[160] = {};

        auto overlay_ready = [&]() -> bool {
            if (!g_notif_ready.load(std::memory_order_acquire)) {
                return false;
            }
            bool ready = false;
            return NotificationModule_IsOverlayReady(&ready) == NOTIFICATION_MODULE_RESULT_SUCCESS && ready;
        };

        auto finish_active_hud = [&]() {
            if (activeHandle != 0 && g_notif_ready.load(std::memory_order_acquire)) {
                NotificationModule_FinishDynamicNotification(activeHandle, 0.1f);
            }
            activeHandle = 0;
            lastHudMode = HUD_NONE;
            lastText[0] = '\0';
        };

        auto show_or_update_hud = [&](int mode, const char *text, NMColor fg, NMColor bg) {
            if (!overlay_ready()) {
                return;
            }
            if (activeHandle != 0 && mode == lastHudMode) {
                if (std::strcmp(lastText, text) != 0) {
                    NotificationModule_UpdateDynamicNotificationText(activeHandle, text);
                    std::snprintf(lastText, sizeof(lastText), "%s", text);
                }
                return;
            }
            finish_active_hud();
            NotificationModuleHandle h = 0;
            if (NotificationModule_AddDynamicNotificationEx(text, &h, fg, bg, nullptr, nullptr, false)
                == NOTIFICATION_MODULE_RESULT_SUCCESS) {
                activeHandle = h;
                lastHudMode = mode;
                std::snprintf(lastText, sizeof(lastText), "%s", text);
            }
        };

        while (!g_worker_stop.load(std::memory_order_acquire)) {
            // 1. Handle async save of recorded macro (off VPADRead thread)
            if (g_save_pending.exchange(false, std::memory_order_acq_rel)) {
                macro_script::Step local[macro_script::max_steps];
                int count = 0;
                int slot = 0;
                ensure_save_lock();
                OSAcquireSpinLock(&g_save_lock);
                count = g_save_count;
                slot  = g_save_slot;
                for (int i = 0; i < count; ++i) {
                    local[i] = g_save_steps[i];
                }
                OSReleaseSpinLock(&g_save_lock);

                if (count > 0) {
                    try {
                        const std::string script =
                            macro_script::serialize(local, static_cast<std::size_t>(count));
                        cfg::save_macro_slot_and_persist(slot, script);
                        if (slot == g_active_slot) {
                            macro::arm_program(script);
                        }
                        post_toast(TOAST_SAVED, slot, count);
                    } catch (...) {
                        post_toast(TOAST_SAVED_EMPTY, slot, 0);
                    }
                }
            }

            // 2. Skip HUD/toast updates when app is inactive or config menu is open
            if (!g_app_active.load(std::memory_order_acquire) || g_injection_suspended) {
                finish_active_hud();
                OSSleepTicks(OSMillisecondsToTicks(100));
                continue;
            }

            // 3. Update live dynamic HUD banner
            const int rec  = g_rec_state;
            const int play = g_play;
            const std::uint64_t now = monotonic_now();
            char buf[160];

            if (rec == REC_COUNTDOWN) {
                const std::uint32_t rem = ticks_to_ms(elapsed_ticks(g_rec_deadline, now));
                std::snprintf(buf, sizeof(buf),
                              "即将录制 [槽位 %d] %.1fs 后开始 | L+R+B 取消",
                              g_rec_slot + 1, static_cast<double>(rem) / 1000.0);
                show_or_update_hud(HUD_REC_COUNTDOWN, buf, {255, 226, 138, 255}, {92, 59, 8, 230});
            } else if (rec == REC_WAIT_RELEASE) {
                std::snprintf(buf, sizeof(buf),
                              "请松开所有按键开始录制 [槽位 %d]",
                              g_rec_slot + 1);
                show_or_update_hud(HUD_REC_WAIT_REL, buf, {255, 226, 138, 255}, {92, 59, 8, 230});
            } else if (rec == REC_ACTIVE) {
                std::snprintf(buf, sizeof(buf),
                              "● 录制中 [槽位 %d] 已录 %d/%d 步 | L+R+- 停止保存",
                              g_rec_slot + 1,
                              g_rec_count,
                              static_cast<int>(macro_script::max_steps));
                show_or_update_hud(HUD_REC_ACTIVE, buf, {255, 255, 255, 255}, {120, 18, 28, 235});
            } else if (play == 1) {
                const std::uint32_t rem = ticks_to_ms(elapsed_ticks(g_arm_deadline, now));
                std::snprintf(buf, sizeof(buf),
                              "▶ 准备执行 [槽位 %d] %.1fs 后开始 | L+R+B 取消",
                              g_active_slot + 1, static_cast<double>(rem) / 1000.0);
                show_or_update_hud(HUD_PLAY_COUNTDOWN, buf, {180, 240, 255, 255}, {15, 55, 75, 230});
            } else if (play == 2) {
                if (g_loop_enabled) {
                    std::snprintf(buf, sizeof(buf),
                                  "↻ 循环执行中 [槽位 %d] 第%d轮 %d/%d | L+R+B 急停",
                                  g_active_slot + 1, g_loop_count + 1, g_step_idx + 1, g_step_count);
                } else {
                    std::snprintf(buf, sizeof(buf),
                                  "▶ 执行中 [槽位 %d] 步骤 %d/%d | L+R+B 急停",
                                  g_active_slot + 1, g_step_idx + 1, g_step_count);
                }
                show_or_update_hud(HUD_PLAY_ACTIVE, buf, {166, 240, 255, 255}, {13, 59, 76, 230});
            } else {
                finish_active_hud();
            }

            // 4. Dispatch one-shot toast notifications only once overlay is ready
            if (g_toast_kind.load(std::memory_order_acquire) != TOAST_NONE && overlay_ready()) {
                const int tk = g_toast_kind.exchange(TOAST_NONE, std::memory_order_acq_rel);
                const int slot = g_toast_slot.load(std::memory_order_relaxed) + 1;
                const int st   = g_toast_steps.load(std::memory_order_relaxed);
                switch (static_cast<ToastKind>(tk)) {
                case TOAST_SAVED:
                    std::snprintf(buf, sizeof(buf), "已保存 [槽位 %d]：共 %d 步 (L+R++ 播放)", slot, st);
                    NotificationModule_AddInfoNotificationEx(buf, 3.0f,
                        {194, 255, 217, 255}, {16, 74, 40, 235}, nullptr, nullptr, false);
                    break;
                case TOAST_SAVED_EMPTY:
                    std::snprintf(buf, sizeof(buf), "[槽位 %d] 未录到有效按键，未覆盖原脚本", slot);
                    NotificationModule_AddInfoNotificationEx(buf, 2.5f,
                        {255, 226, 138, 255}, {92, 59, 8, 230}, nullptr, nullptr, false);
                    break;
                case TOAST_PLAY_DONE:
                    std::snprintf(buf, sizeof(buf), "✓ [槽位 %d] 执行完成", slot);
                    NotificationModule_AddInfoNotificationEx(buf, 1.8f,
                        {194, 255, 217, 255}, {16, 74, 40, 220}, nullptr, nullptr, false);
                    break;
                case TOAST_STOPPED:
                    NotificationModule_AddInfoNotificationEx("■ 已停止", 1.5f,
                        {255, 210, 210, 255}, {80, 24, 24, 225}, nullptr, nullptr, false);
                    break;
                case TOAST_NO_STEPS:
                    std::snprintf(buf, sizeof(buf), "[槽位 %d] 为空，请先按 L+R+- 录制", slot);
                    NotificationModule_AddInfoNotificationEx(buf, 2.5f,
                        {255, 226, 138, 255}, {92, 59, 8, 230}, nullptr, nullptr, false);
                    break;
                default:
                    break;
                }
            }

            const std::uint32_t sleep_ms =
                (rec != REC_IDLE || play != 0 || activeHandle != 0) ? 40u : 100u;
            OSSleepTicks(OSMillisecondsToTicks(sleep_ms));
        }

        finish_active_hud();
    }

} // namespace


namespace macro {

    void
    init_notifications() noexcept
    {
        ensure_save_lock();
        const auto res = NotificationModule_InitLibrary();
        g_notif_ready.store(res == NOTIFICATION_MODULE_RESULT_SUCCESS, std::memory_order_release);
    }

    void
    deinit_notifications() noexcept
    {
        if (g_notif_ready.exchange(false, std::memory_order_acq_rel)) {
            NotificationModule_DeInitLibrary();
        }
    }

    void
    on_app_start() noexcept
    {
        ensure_save_lock();
        g_app_active.store(true, std::memory_order_release);
        g_worker_stop.store(false, std::memory_order_release);
        if (!g_worker.joinable()) {
            g_worker = std::thread(hud_worker_loop);
        }
    }

    void
    on_acquired_foreground() noexcept
    {
        g_app_active.store(true, std::memory_order_release);
    }

    void
    on_release_foreground() noexcept
    {
        g_app_active.store(false, std::memory_order_release);
        disarm();
    }

    void
    on_app_ends() noexcept
    {
        g_app_active.store(false, std::memory_order_release);
        disarm();
        g_toast_kind.store(TOAST_NONE, std::memory_order_release);
        g_worker_stop.store(true, std::memory_order_release);
        if (g_worker.joinable()) {
            g_worker.join();
        }
    }

    void
    set_delay_ms(std::uint32_t ms) noexcept
    {
        g_delay_ms = clamp_ms(ms, 200u, 5000u);
    }

    std::uint32_t
    delay_ms() noexcept
    {
        return g_delay_ms;
    }

    void
    set_enabled(bool enabled) noexcept
    {
        __sync_synchronize();
        g_enabled = enabled;
        if (!enabled) {
            g_play = 0;
            g_rec_state = REC_IDLE;
        }
        __sync_synchronize();
    }

    void
    set_trigger_mode(int mode) noexcept
    {
        g_trigger_mode = std::clamp(mode, 0, 2);
    }

    void
    set_loop_enabled(bool loop) noexcept
    {
        g_loop_enabled = loop;
    }

    void
    set_active_slot(int slot_zero_based) noexcept
    {
        g_active_slot = std::clamp(slot_zero_based, 0, 7);
    }

    bool
    is_recording() noexcept
    {
        return g_rec_state != REC_IDLE;
    }

    bool
    is_playing() noexcept
    {
        return g_play != 0;
    }

    void
    disarm() noexcept
    {
        __sync_synchronize();
        g_play = 0;
        g_rec_state = REC_IDLE;
        g_rec_holding = false;
        g_rec_count = 0;
        g_rec_has_idle_start = false;
        g_hk_rec_latched = false;
        g_hk_play_latched = false;
        g_hk_stop_latched = false;
        __sync_synchronize();
    }

    void
    set_injection_suspended(bool suspended) noexcept
    {
        __sync_synchronize();
        g_injection_suspended = suspended;
        __sync_synchronize();
    }

    void
    arm_program(const char *utf8, std::size_t len) noexcept
    {
        std::string s;
        if (utf8 != nullptr && len > 0) {
            s.assign(utf8, utf8 + len);
        }

        macro_script::Step local[macro_script::max_steps];
        std::size_t n = 0;
        macro_script::parse(s, local, &n);

        __sync_synchronize();
        g_play       = 0;
        g_step_count = 0;
        __sync_synchronize();

        if (n == 0) {
            return;
        }

        for (std::size_t i = 0; i < n; ++i) {
            g_steps[i] = local[i];
        }

        __sync_synchronize();
        g_step_count = static_cast<int>(n);
        __sync_synchronize();
    }

    void
    arm_after_menu_close() noexcept
    {
        if (!g_enabled) {
            disarm();
            return;
        }
        const std::uint64_t now = monotonic_now();
        const std::uint64_t start = now + ms_to_ticks(g_delay_ms);
        __sync_synchronize();
        g_rec_state    = REC_IDLE;
        g_step_idx     = 0;
        g_sub          = 0;
        g_loop_count   = 0;
        g_phase_start  = now;
        g_arm_deadline = start;
        g_play         = (g_step_count > 0) ? 1 : 0;
        __sync_synchronize();
    }

    void
    arm_record_after_menu_close(int slot_zero_based) noexcept
    {
        if (!g_enabled) {
            disarm();
            return;
        }
        const std::uint64_t now = monotonic_now();
        __sync_synchronize();
        g_play         = 0;
        g_rec_slot     = std::clamp(slot_zero_based, 0, 7);
        g_rec_count    = 0;
        g_rec_holding  = false;
        g_rec_has_idle_start = false;
        g_rec_deadline = now + ms_to_ticks(g_delay_ms);
        g_rec_state    = REC_COUNTDOWN;
        __sync_synchronize();
    }

    void
    on_vpad_read(VPADChan chan,
                 VPADStatus *buffers,
                 std::int32_t read_count,
                 VPADReadError *out_error) noexcept
    {
        if (!g_app_active.load(std::memory_order_acquire) || g_injection_suspended || !g_enabled) {
            return;
        }
        if (chan != VPAD_CHAN_0 || read_count <= 0 || buffers == nullptr) {
            return;
        }
        if (out_error != nullptr && *out_error != VPAD_READ_SUCCESS) {
            return;
        }

        VPADStatus &s = buffers[0];
        const std::uint64_t now = monotonic_now();
        const std::uint32_t raw_hold = s.hold;

        // Edge-triggered in-game hotkeys
        const bool stop_held = (raw_hold & kHotkeyStop) == kHotkeyStop;
        const bool rec_held  = (raw_hold & kHotkeyRecord) == kHotkeyRecord;
        const bool play_held = (raw_hold & kHotkeyPlay) == kHotkeyPlay;

        if (stop_held && !g_hk_stop_latched) {
            g_hk_stop_latched = true;
            if (g_play != 0 || g_rec_state != REC_IDLE) {
                disarm();
                post_toast(TOAST_STOPPED);
            }
            return;
        } else if (!stop_held) {
            g_hk_stop_latched = false;
        }

        if (rec_held && !g_hk_rec_latched) {
            g_hk_rec_latched = true;
            if (g_rec_state == REC_ACTIVE) {
                rec_finish_and_queue_save(now, true);
            } else if (g_rec_state != REC_IDLE) {
                disarm();
                post_toast(TOAST_STOPPED);
            } else {
                rec_start_now(g_active_slot, now, true);
            }
            return;
        } else if (!rec_held) {
            g_hk_rec_latched = false;
        }

        if (play_held && !g_hk_play_latched) {
            g_hk_play_latched = true;
            const int tm = g_trigger_mode;
            if (tm == 0 || tm == 2) {
                if (g_rec_state != REC_IDLE) {
                    disarm();
                    post_toast(TOAST_STOPPED);
                } else if (g_play != 0) {
                    disarm();
                    post_toast(TOAST_STOPPED);
                } else if (g_step_count > 0) {
                    __sync_synchronize();
                    g_step_idx     = 0;
                    g_loop_count   = 0;
                    g_phase_start  = now;
                    g_sub          = (g_steps[0].pre_gap_ms == 0u) ? 1 : 0;
                    g_play         = 2;
                    __sync_synchronize();
                } else {
                    post_toast(TOAST_NO_STEPS, g_active_slot, 0);
                }
            }
            return;
        } else if (!play_held) {
            g_hk_play_latched = false;
        }

        // Live recording state machine
        const int rec = g_rec_state;
        if (rec != REC_IDLE) {
            const std::uint32_t mask = raw_hold & kRecordableMask;
            const float lx = quantize_axis(s.leftStick.x);
            const float ly = quantize_axis(s.leftStick.y);
            const float rx = quantize_axis(s.rightStick.x);
            const float ry = quantize_axis(s.rightStick.y);
            const bool any_input = (mask != 0u || lx != 0.f || ly != 0.f || rx != 0.f || ry != 0.f);

            if (rec == REC_COUNTDOWN) {
                if (now >= g_rec_deadline) {
                    __sync_synchronize();
                    g_rec_state = any_input ? REC_WAIT_RELEASE : REC_ACTIVE;
                    __sync_synchronize();
                }
                return;
            }
            if (rec == REC_WAIT_RELEASE) {
                if (!any_input) {
                    __sync_synchronize();
                    g_rec_state = REC_ACTIVE;
                    __sync_synchronize();
                }
                return;
            }
            if (rec == REC_ACTIVE) {
                if (g_rec_count >= static_cast<int>(macro_script::max_steps)) {
                    rec_finish_and_queue_save(now, false);
                    return;
                }
                const bool state_changed =
                    (mask != g_rec_cur_mask ||
                     lx != g_rec_cur_lx || ly != g_rec_cur_ly ||
                     rx != g_rec_cur_rx || ry != g_rec_cur_ry);

                if (!g_rec_holding) {
                    if (any_input) {
                        g_rec_holding    = true;
                        g_rec_cur_mask   = mask;
                        g_rec_cur_lx     = lx;
                        g_rec_cur_ly     = ly;
                        g_rec_cur_rx     = rx;
                        g_rec_cur_ry     = ry;
                        g_rec_hold_start = now;
                    }
                } else if (state_changed) {
                    rec_commit_step(now);
                    if (any_input && g_rec_count < static_cast<int>(macro_script::max_steps)) {
                        g_rec_holding    = true;
                        g_rec_cur_mask   = mask;
                        g_rec_cur_lx     = lx;
                        g_rec_cur_ly     = ly;
                        g_rec_cur_rx     = rx;
                        g_rec_cur_ry     = ry;
                        g_rec_hold_start = now;
                    }
                    if (g_rec_count >= static_cast<int>(macro_script::max_steps)) {
                        rec_finish_and_queue_save(now, false);
                    }
                }
            }
            return;
        }

        // Playback state machine
        __sync_synchronize();
        const int play = g_play;
        const int n    = g_step_count;
        if (play == 0 || n <= 0) {
            return;
        }

        if (play == 1) {
            if (now < g_arm_deadline) {
                return;
            }
            __sync_synchronize();
            g_step_idx    = 0;
            g_phase_start = now;
            g_play        = 2;
            g_sub         = (g_steps[0].pre_gap_ms == 0u) ? 1 : 0;
            __sync_synchronize();
            return;
        }

        const int idx = g_step_idx;
        if (idx < 0 || idx >= n) {
            __sync_synchronize();
            g_play = 0;
            __sync_synchronize();
            return;
        }

        const macro_script::Step &st = g_steps[idx];
        const std::uint64_t elapsed  = elapsed_ticks(now, g_phase_start);
        const int sub                = g_sub;

        auto advance_step = [&]() {
            const int next = idx + 1;
            if (next >= n) {
                if (g_loop_enabled) {
                    g_loop_count  = g_loop_count + 1;
                    g_step_idx    = 0;
                    g_sub         = 0;
                    g_phase_start = now;
                    g_arm_deadline = now + ms_to_ticks(kLoopGapMs);
                    g_play        = 1;
                } else {
                    g_play = 0;
                    post_toast(TOAST_PLAY_DONE, g_active_slot, n);
                }
                __sync_synchronize();
                return;
            }
            g_step_idx    = next;
            g_sub         = (g_steps[next].pre_gap_ms == 0u) ? 1 : 0;
            g_phase_start = now;
            __sync_synchronize();
        };

        if (sub == 0) {
            if (elapsed >= ms_to_ticks(st.pre_gap_ms)) {
                __sync_synchronize();
                g_phase_start = now;
                g_sub         = 1;
                __sync_synchronize();
            }
            return;
        }

        if (!macro_script::step_has_follow_phase(st)) {
            if (sub == 1) {
                s.trigger |= st.mask;
                s.hold |= st.mask;
                apply_step_stick(s, st);
                __sync_synchronize();
                g_phase_start = now;
                g_sub         = 2;
                __sync_synchronize();
                return;
            }
            if (sub == 2) {
                s.hold |= st.mask;
                apply_step_stick(s, st);
                if (elapsed >= ms_to_ticks(st.hold_ms)) {
                    __sync_synchronize();
                    g_phase_start = now;
                    g_sub         = 3;
                    __sync_synchronize();
                }
                return;
            }
            if (sub == 3) {
                s.release |= st.mask;
                s.hold &= ~st.mask;
                release_step_stick(s, st);
                __sync_synchronize();
                advance_step();
            }
            return;
        }

        // Staggered two-phase step
        if (sub == 1) {
            s.trigger |= st.mask;
            s.hold |= st.mask;
            apply_step_stick(s, st);
            __sync_synchronize();
            g_phase_start = now;
            g_sub         = 2;
            __sync_synchronize();
            return;
        }
        if (sub == 2) {
            s.hold |= st.mask;
            apply_step_stick(s, st);
            if (elapsed >= ms_to_ticks(st.follow_delay_ms)) {
                __sync_synchronize();
                g_phase_start = now;
                g_sub         = 3;
                __sync_synchronize();
            }
            return;
        }
        if (sub == 3) {
            s.trigger |= st.mask_follow;
            s.hold |= st.mask | st.mask_follow;
            apply_merged_sticks(s, st);
            __sync_synchronize();
            g_phase_start = now;
            g_sub         = 4;
            __sync_synchronize();
            return;
        }
        if (sub == 4) {
            s.hold |= st.mask | st.mask_follow;
            apply_merged_sticks(s, st);
            if (elapsed >= ms_to_ticks(st.hold_ms)) {
                __sync_synchronize();
                g_phase_start = now;
                g_sub         = 5;
                __sync_synchronize();
            }
            return;
        }
        if (sub == 5) {
            const std::uint32_t full = st.mask | st.mask_follow;
            s.release |= full;
            s.hold &= ~full;
            release_combined_sticks(s, st);
            __sync_synchronize();
            advance_step();
        }
    }

} // namespace macro

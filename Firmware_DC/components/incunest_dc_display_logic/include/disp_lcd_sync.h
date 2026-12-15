/*
 * Keeps the picture of the RGB panel in its place.
 *
 * The frame buffer is sent to the panel as an endless stream, one frame
 * after another, by a DMA that the driver of ESP-IDF restarts only when it
 * is asked to or when it counts a missed refill of its bounce buffers. A
 * restart is done in the VSYNC interrupt and must be over before the first
 * visible line: if that interrupt comes late, the stream starts when the
 * panel is already taking pixels and the picture stays shifted, down and
 * sideways, until the next restart. Nothing in the driver sees that (its own
 * note: lcd_rgb_panel_try_restart_transmission in esp_lcd_panel_rgb.c), and
 * with no restart every frame (CONFIG_LCD_RGB_RESTART_IN_VSYNC, left off:
 * see sdkconfig.defaults) the shift is for good. Seen on the bench on
 * 2026-12-15, after a screenshot: shifted for minutes.
 *
 * What was measured on the bench that day (800x480 at 20 MHz, bounce buffers
 * of 24 lines, frame buffer in PSRAM at 80 MHz):
 *   - a refill takes some 0.6 ms of the 0.98 ms there are for it, in the
 *     interrupt of the DMA. The last one of a frame starts with the vertical
 *     blanking (0.82 ms), so the VSYNC interrupt always waits for it and
 *     runs with 0.1 to 0.25 ms left before the first visible line;
 *   - a task that copies much PSRAM (a screenshot, a whole redraw) takes
 *     bandwidth from the refills. If they fall behind, one is missed and the
 *     driver restarts, in a VSYNC interrupt that is late for the same reason;
 *   - idle, the VSYNC interrupt comes within +-10 us of its time, now and
 *     then 30 to 150 us late; during a transfer over WiFi, 150 to 800 us
 *     late most of the time; while 750 kB of PSRAM are copied, up to 12 ms.
 *
 * The current display has a safety net for this (drivers/lcd_recover.h and
 * lcd_diagnostics_log in its UITask.cpp); this is that net, stricter:
 *   - every restart of ours is done in a VSYNC interrupt that came in time
 *     (vsync() says so, from inside that interrupt), so it can not shift the
 *     picture. One asked for waits for the next VSYNC in time;
 *   - a VSYNC interrupt that comes late asks for a restart: the driver may
 *     have done one of its own in it, and nobody is told. If it did not, a
 *     restart in time changes nothing on the screen;
 *   - as in the current display, every kWindowMs the frames sent whole are
 *     counted against the VSYNCs: a difference means lost refills.
 *
 * "In time" is told against the time the interrupt usually comes at, a whole
 * number of frames before: the interrupt clock and the pixel clock come from
 * the same oscillator. That reference follows the interrupts slowly (down
 * faster than up, so it sits at their early side) and only the ones near it;
 * one that comes much earlier is as suspect as a late one, since half a
 * frame late and half a frame early look the same.
 *
 * Pure logic, tested on the PC (test_dc_disp_lcd_sync). vsync() and
 * frameDone() are called from interrupts, request() and poll() from tasks:
 * what they share is atomic.
 */
#pragma once

#include <atomic>
#include <cstdint>

class DispLcdSync {
 public:
  // A restart is done in an interrupt no later than this after its usual
  // time: half of the least time measured to be left then.
  static constexpr int32_t kInTimeUs = 60;
  // Later than this, a restart of the driver is not trusted. Between the
  // two, nothing: it is trusted and none of ours is done.
  static constexpr int32_t kLateUs = 100;
  // Earlier than this is not "early" but something else (the interrupt is
  // held back some 0.25 ms by the refill, no more).
  static constexpr int32_t kEarlyUs = 600;
  // After the start, or after losing the reference: frames in which the
  // reference is found, faster, and nothing is restarted.
  static constexpr uint32_t kWarmFrames = 200;
  // Frames in a row far from the reference after which it is taken anew.
  static constexpr uint32_t kLostFrames = 150;
  static constexpr uint32_t kWindowMs    = 3000;
  static constexpr uint32_t kMismatchMax = 2; // read skew between the two counts

  // One frame of the stream: its pixel clocks, blanking included, and the
  // frequency of that clock. The frame need not be a whole number of
  // microseconds.
  DispLcdSync(uint32_t frame_pclk, uint32_t pclk_hz)
      : frame_us_(static_cast<uint32_t>(static_cast<uint64_t>(frame_pclk) * 1000000u / pclk_hz)),
        frame_rem_(static_cast<uint32_t>(static_cast<uint64_t>(frame_pclk) * 1000000u % pclk_hz)),
        pclk_hz_(pclk_hz)
  {
  }

  // VSYNC interrupt. true: restart the transfer now, in this interrupt (it
  // came in time and a restart is wanted).
  bool vsync(int64_t now_us)
  {
    frames_.fetch_add(1, std::memory_order_relaxed);
    if (!anchored_) {
      anchor(now_us);
      return false; // the first one: nothing to tell its time by
    }
    const int64_t t    = static_cast<int64_t>(frame_us_);
    const int64_t gone = (now_us - prev_us_ + t / 2) / t; // frames since the last interrupt
    prev_us_           = now_us; // (less than half a frame after a late one: gone is 0)
    const int64_t n = (now_us - ref_us_ + t / 2) / t;
    ref_rem_ += static_cast<uint64_t>(n) * frame_rem_;
    ref_us_ += n * t + static_cast<int64_t>(ref_rem_ / pclk_hz_);
    ref_rem_ %= pclk_hz_;
    const int64_t off = now_us - ref_us_; // within half a frame either way
    const bool near   = off >= -kEarlyUs && off <= kEarlyUs;
    if (near) {
      far_run_ = 0;
      // In eighths of a microsecond: 1 up, 4 down (16 times that while warm).
      const int step = warm_ > 0 ? 16 : 1;
      if (off > 0) {
        ref_frac_ += step;
      } else if (off < 0) {
        ref_frac_ -= 4 * step;
      }
      ref_us_ += ref_frac_ / 8;
      ref_frac_ %= 8;
    } else if (++far_run_ >= kLostFrames) {
      anchor(now_us);
      ref_resets_.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    if (warm_ > 0) {
      warm_--;
      return false;
    }
    if (gone > 1) {
      // A VSYNC went by with no interrupt of its own.
      skipped_.fetch_add(static_cast<uint32_t>(gone - 1), std::memory_order_relaxed);
    }
    if (gone > 1 || off > kLateUs || off < -kEarlyUs) {
      late_.fetch_add(1, std::memory_order_relaxed);
      const int64_t a  = off < 0 ? -off : off;
      const uint32_t e = static_cast<uint32_t>(a);
      if (e > worst_late_us_.load(std::memory_order_relaxed)) {
        worst_late_us_.store(e, std::memory_order_relaxed);
      }
      want_.store(true, std::memory_order_relaxed);
      return false;
    }
    if (off <= kInTimeUs && want_.exchange(false, std::memory_order_relaxed)) {
      restarts_.fetch_add(1, std::memory_order_relaxed);
      return true;
    }
    return false;
  }

  // "A whole frame was handed to the DMA" interrupt.
  void frameDone() { done_.fetch_add(1, std::memory_order_relaxed); }

  // Any task: restart the transfer at the next VSYNC that comes in time.
  void request()
  {
    requests_.fetch_add(1, std::memory_order_relaxed);
    want_.store(true, std::memory_order_relaxed);
  }

  // UI task, every pass: the count of frames sent whole.
  void poll(uint32_t now_ms)
  {
    const uint32_t frames = frames_.load(std::memory_order_relaxed);
    const uint32_t done   = done_.load(std::memory_order_relaxed);
    if (!window_open_) {
      window_open_ = true;
      window_ms_   = now_ms;
      win_frames_  = frames;
      win_done_    = done;
    } else if (now_ms - window_ms_ >= kWindowMs) {
      const uint32_t f    = frames - win_frames_;
      const uint32_t dn   = done - win_done_;
      const uint32_t diff = f > dn ? f - dn : dn - f;
      if (diff > kMismatchMax) {
        mismatches_++;
        want_.store(true, std::memory_order_relaxed);
      }
      window_ms_  = now_ms;
      win_frames_ = frames;
      win_done_   = done;
    }
  }

  struct Stats {
    uint32_t frames;        // VSYNCs seen
    uint32_t done;          // frames sent whole
    uint32_t late;          // VSYNC interrupts out of their time (each wants a restart)
    uint32_t worst_late_us; // the farthest of them
    uint32_t restarts;      // restarts done, all in a VSYNC in time
    uint32_t requests;      // restarts asked for by request()
    uint32_t mismatches;    // windows with frames not sent whole
    uint32_t skipped;       // VSYNCs with no interrupt of their own
    uint32_t ref_resets;    // times the reference was lost and taken anew
    bool pending;           // a restart is wanted and not done yet
  };
  Stats stats() const
  {
    return {frames_.load(std::memory_order_relaxed),
            done_.load(std::memory_order_relaxed),
            late_.load(std::memory_order_relaxed),
            worst_late_us_.load(std::memory_order_relaxed),
            restarts_.load(std::memory_order_relaxed),
            requests_.load(std::memory_order_relaxed),
            mismatches_,
            skipped_.load(std::memory_order_relaxed),
            ref_resets_.load(std::memory_order_relaxed),
            want_.load(std::memory_order_relaxed)};
  }

 private:
  void anchor(int64_t now_us)
  {
    anchored_ = true;
    ref_us_   = now_us;
    ref_rem_  = 0;
    ref_frac_ = 0;
    prev_us_  = now_us;
    far_run_  = 0;
    warm_     = kWarmFrames;
  }

  const uint32_t frame_us_;
  const uint32_t frame_rem_; // what is left of the frame, in 1/pclk_hz_ of a microsecond
  const uint32_t pclk_hz_;
  // Interrupt only.
  bool anchored_     = false;
  int64_t ref_us_    = 0; // usual time of the interrupt, moved on a frame at a time
  uint64_t ref_rem_  = 0; // frame_rem_ carried over
  int ref_frac_      = 0; // eighths of a microsecond on top of it
  int64_t prev_us_   = 0;
  uint32_t far_run_  = 0;
  uint32_t warm_     = 0;
  // Shared.
  std::atomic<uint32_t> frames_{0};
  std::atomic<uint32_t> done_{0};
  std::atomic<uint32_t> late_{0};
  std::atomic<uint32_t> worst_late_us_{0};
  std::atomic<uint32_t> restarts_{0};
  std::atomic<uint32_t> requests_{0};
  std::atomic<uint32_t> skipped_{0};
  std::atomic<uint32_t> ref_resets_{0};
  std::atomic<bool> want_{false};
  // UI task only.
  bool window_open_    = false;
  uint32_t window_ms_  = 0;
  uint32_t win_frames_ = 0;
  uint32_t win_done_   = 0;
  uint32_t mismatches_ = 0;
};

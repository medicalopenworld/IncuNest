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
 * That net alone was not enough (bench, 2026-12-16). With the picture
 * shifted the refills come at another time of the frame, one of them is
 * still copying when the VSYNC comes, and then every VSYNC interrupt is late:
 * the restart waited for one in time that never came, and the picture stayed
 * shifted with the net on. So the place of the picture is also measured, and
 * there is a second way back:
 *   - the refill that hands over the end of a frame comes two refills before
 *     the VSYNC interrupt (they are chained: each waits for the one before).
 *     That gap was 1970 to 1973 us on the bench with the picture in its
 *     place, and 1962, 1945, 2400, 2800, 2955... with it shifted. A refill
 *     that runs slow makes it shorter and one that finds its lines in the
 *     cache makes it longer, so what is looked at is the value most frames
 *     of a group agree on;
 *   - it is not taken against the VSYNC interrupt itself, which waits for a
 *     refill and so moves with a small shift (the gap between the two stayed
 *     at 1971 with the picture 8 us aside), nor against its usual time,
 *     which follows it. It is taken against a grid of whole frames laid when
 *     the transfer starts and never touched again: the timer and the pixel
 *     clock come from the same oscillator, so the grid does not drift;
 *   - the gap of the first frames after the transfer starts (at power-up, or
 *     from scratch later) is the reference: the picture is in its place then
 *     by construction. The longest one agreed on in the first seconds, since
 *     at power-up the refills run slow for a while. Its value depends on how
 *     late the interrupt the grid was laid in came, so it is only compared
 *     with itself. A different one later asks for a restart;
 *   - when a restart has waited too long for a VSYNC in time, or the gap
 *     stays wrong after restarts, the transfer is started from scratch, as at
 *     power-up (controller stopped and reset): that puts the picture in its
 *     place whenever it is done, at the price of one broken frame. frameDone()
 *     says when, since it must be done from the interrupt of a refill (see
 *     drivers/lcd_panel.cpp of the display). Done from there, 30 of 30
 *     shifted pictures came back on the bench.
 *
 * "In time" is told against the time the interrupt usually comes at, a whole
 * number of frames before: the interrupt clock and the pixel clock come from
 * the same oscillator. That reference follows the interrupts slowly (down
 * faster than up, so it sits at their early side) and only the ones near it;
 * one that comes much earlier is as suspect as a late one, since half a
 * frame late and half a frame early look the same.
 *
 * Pure logic, tested on the PC (test_dc_disp_lcd_sync). vsync(), frameDone()
 * and hardRestarted() are called from interrupts, request() and poll() from
 * tasks: what they share is atomic.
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
  // The gap between the end of a frame and its VSYNC is looked at in groups
  // of this many frames (half a second).
  static constexpr uint32_t kGapFrames = 25;
  // Frames within this of each other agree, and farther than this from the
  // reference a frame is not in its place (in place most frames stayed
  // within 2 us; the least shift seen moved them by 7).
  static constexpr int32_t kGapTolUs = 4;
  // Frames of a group that must agree for it to say where the picture is
  // (most of them), and frames at the reference that are enough to say that
  // it is in its place (idle, 15 to 18 of 25 were there on the bench; under
  // load fewer, and the others anywhere).
  static constexpr uint32_t kGapQuorum = 13;
  static constexpr uint32_t kGapSeen   = 6;
  // Groups of frames after the first one in which the reference of the gap
  // can still go up, and by how much each time. Fewer than the frames the
  // reference of the interrupt takes, so that it is settled when the restart
  // that follows is done.
  static constexpr uint32_t kGapLearnWindows = 6;
  static constexpr int32_t kGapSettleUs      = 40;
  // Groups of frames in a row with a wrong gap after which the transfer is
  // started from scratch: the first one asks for a restart, the second says
  // that it was not done or did not help.
  static constexpr uint32_t kHardWindows = 2;
  // VSYNCs in a row with a restart waiting and none of them in time, after
  // which the transfer is started from scratch (a second and a half).
  static constexpr uint32_t kStuckFrames = 75;

  // One frame of the stream: its pixel clocks, blanking included, and the
  // frequency of that clock. The frame need not be a whole number of
  // microseconds. refill_pclk: the pixel clocks between two refills of the
  // bounce buffers (their lines, blanking included); 0 if there are none,
  // and then the place of the picture is not measured.
  DispLcdSync(uint32_t frame_pclk, uint32_t pclk_hz, uint32_t refill_pclk = 0)
      : frame_us_(static_cast<uint32_t>(static_cast<uint64_t>(frame_pclk) * 1000000u / pclk_hz)),
        frame_rem_(static_cast<uint32_t>(static_cast<uint64_t>(frame_pclk) * 1000000u % pclk_hz)),
        pclk_hz_(pclk_hz),
        gap_nominal_us_(
            static_cast<uint32_t>(static_cast<uint64_t>(refill_pclk) * 2000000u / pclk_hz))
  {
  }

  // Before the first interrupt, should the bounce buffers have turned out
  // to be of another size than the one given at the start.
  void setRefill(uint32_t refill_pclk)
  {
    gap_nominal_us_ =
        static_cast<uint32_t>(static_cast<uint64_t>(refill_pclk) * 2000000u / pclk_hz_);
  }

  // VSYNC interrupt. true: restart the transfer now, in this interrupt (it
  // came in time and a restart is wanted).
  bool vsync(int64_t now_us)
  {
    frames_.fetch_add(1, std::memory_order_relaxed);
    if (rehome_.exchange(false, std::memory_order_relaxed)) {
      // The transfer was started from scratch: the frames are at another
      // time now, and the gap is to be found again.
      anchored_ = false;
    }
    if (!anchored_) {
      anchor(now_us);
      // The transfer has just started: the grid of the gap is laid here and
      // the gap of the frames that follow is the one of a picture in its
      // place.
      base_us_  = now_us;
      base_rem_ = 0;
      have_g0_  = false;
      gap_ref_.store(0, std::memory_order_relaxed);
      gapWindow();
      return false; // the first one: nothing to tell its time by
    }
    const int64_t t    = static_cast<int64_t>(frame_us_);
    const int64_t gone = (now_us - prev_us_ + t / 2) / t; // frames since the last interrupt
    prev_us_           = now_us; // (less than half a frame after a late one: gone is 0)
    const int64_t n = (now_us - ref_us_ + t / 2) / t;
    ref_rem_ += static_cast<uint64_t>(n) * frame_rem_;
    ref_us_ += n * t + static_cast<int64_t>(ref_rem_ / pclk_hz_);
    ref_rem_ %= pclk_hz_;
    base_rem_ += static_cast<uint64_t>(n) * frame_rem_;
    base_us_ += n * t + static_cast<int64_t>(base_rem_ / pclk_hz_);
    base_rem_ %= pclk_hz_;
    const int64_t off = now_us - ref_us_; // within half a frame either way
    // The gap of the frame that ends here, as its distance from two refills.
    bool has_gap = false;
    int32_t dev  = 0;
    if (gap_nominal_us_ > 0 && fresh_done_.exchange(false, std::memory_order_relaxed)) {
      const int32_t f = static_cast<int32_t>(frame_us_);
      const int32_t d = static_cast<int32_t>(static_cast<uint32_t>(base_us_) -
                                             done_us_.load(std::memory_order_relaxed));
      const int32_t g = ((d % f) + f) % f;
      dev             = g - static_cast<int32_t>(gap_nominal_us_);
      dev             = dev > f / 2 ? dev - f : dev < -f / 2 ? dev + f : dev;
      has_gap         = true;
      gap_us_.store(static_cast<uint32_t>(g), std::memory_order_relaxed);
    }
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
    if (has_gap) {
      watchGap(dev);
    }
    if (warm_ > 0) {
      if (--warm_ == 0) {
        // Whatever happened while the reference was being found (the gap
        // can only ask for a start from scratch meanwhile), go on from a
        // restart done in time.
        want_.store(true, std::memory_order_relaxed);
      }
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
    } else if (off <= kInTimeUs && want_.exchange(false, std::memory_order_relaxed)) {
      restarts_.fetch_add(1, std::memory_order_relaxed);
      stuck_ = 0;
      gapWindow();
      return true;
    }
    if (!want_.load(std::memory_order_relaxed)) {
      stuck_ = 0;
    } else if (++stuck_ >= kStuckFrames) {
      stuck_ = 0;
      hard_.store(true, std::memory_order_relaxed);
    }
    return false;
  }

  // The gap of the last frame, in microseconds (bench trace).
  uint32_t gapUs() const { return gap_us_.load(std::memory_order_relaxed); }

  // "A whole frame was handed to the DMA" interrupt (the one of the refill
  // that takes its last lines). true: start the transfer from scratch now,
  // from this interrupt, and then call hardRestarted().
  bool frameDone(int64_t now_us)
  {
    done_us_.store(static_cast<uint32_t>(now_us), std::memory_order_relaxed);
    fresh_done_.store(true, std::memory_order_relaxed);
    done_.fetch_add(1, std::memory_order_relaxed);
    return hard_.exchange(false, std::memory_order_relaxed);
  }

  // The transfer was started from scratch (same interrupt as frameDone()).
  void hardRestarted()
  {
    hards_.fetch_add(1, std::memory_order_relaxed);
    want_.store(false, std::memory_order_relaxed);
    rehome_.store(true, std::memory_order_relaxed);
  }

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
    uint32_t shifted;       // groups of frames whose gap said "not in its place"
    uint32_t hards;         // times the transfer was started from scratch
    uint32_t gap_us;        // the gap of the last group of frames, against the grid
    uint32_t gap_ref_us;    // the same with the picture in its place (0: not known yet)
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
            shifted_.load(std::memory_order_relaxed),
            hards_.load(std::memory_order_relaxed),
            gap_best_.load(std::memory_order_relaxed),
            gap_ref_.load(std::memory_order_relaxed),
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
    stuck_     = 0;
    shift_run_ = 0;
  }

  // A new group of frames for the gap.
  void gapWindow() { win_n_ = 0; }

  // The gap of one frame (interrupt). A refill that runs slow makes it
  // shorter, by any amount; one that finds its lines in the cache makes it
  // longer (seen with cache lines of 64 bytes: 44 to 200 us, one frame now
  // and then). So neither the longest nor the mean of a group says where the
  // picture is: the value most of its frames agree on does.
  void watchGap(int32_t dev)
  {
    win_[win_n_] = static_cast<int16_t>(dev > 30000 ? 30000 : dev < -30000 ? -30000 : dev);
    if (++win_n_ < kGapFrames) {
      return;
    }
    gapWindow();
    // The value with most frames within kGapTolUs of it, and how many.
    int32_t best    = 0;
    uint32_t best_n = 0;
    for (uint32_t i = 0; i < kGapFrames; i++) {
      const uint32_t n = near(win_[i]);
      if (n > best_n) {
        best_n = n;
        best   = win_[i];
      }
    }
    const bool agreed = best_n >= kGapQuorum;
    if (!have_g0_) {
      // The first group after the transfer started in which most frames
      // agree.
      if (agreed) {
        g0_      = best;
        have_g0_ = true;
        learn_   = kGapLearnWindows;
        gap_ref_.store(gapOf(best), std::memory_order_relaxed);
        gap_best_.store(gapOf(best), std::memory_order_relaxed);
      }
      return;
    }
    if (learn_ > 0) {
      // Right after power-up the refills run slow for seconds on end (the
      // first screen is drawn, the radio starts) and whole groups come out
      // short: 5, 8, 14, 14 us over two refills in the first two seconds of
      // a start on the bench. The reference is the longest one agreed on.
      --learn_;
      if (!agreed || best <= g0_) {
        shift_run_ = 0;
        return;
      }
      if (best - g0_ <= kGapSettleUs) {
        g0_ = best;
        gap_ref_.store(gapOf(best), std::memory_order_relaxed);
        gap_best_.store(gapOf(best), std::memory_order_relaxed);
        shift_run_ = 0;
        return;
      }
    } else if (near(g0_) >= kGapSeen) {
      gap_best_.store(gapOf(g0_), std::memory_order_relaxed);
      shift_run_ = 0;
      return;
    } else if (!agreed) {
      return; // too busy to tell: neither in its place nor anywhere else
    }
    gap_best_.store(gapOf(best), std::memory_order_relaxed);
    shifted_.fetch_add(1, std::memory_order_relaxed);
    want_.store(true, std::memory_order_relaxed);
    if (++shift_run_ >= kHardWindows) {
      shift_run_ = 0;
      hard_.store(true, std::memory_order_relaxed);
    }
  }

  // How many frames of the group are within kGapTolUs of this value.
  uint32_t near(int32_t v) const
  {
    uint32_t n = 0;
    for (uint32_t i = 0; i < kGapFrames; i++) {
      const int32_t d = win_[i] - v;
      n += (d <= kGapTolUs && d >= -kGapTolUs) ? 1u : 0u;
    }
    return n;
  }

  // From microseconds over two refills to the gap itself.
  uint32_t gapOf(int32_t dev) const
  {
    const int32_t f = static_cast<int32_t>(frame_us_);
    return static_cast<uint32_t>(((static_cast<int32_t>(gap_nominal_us_) + dev) % f + f) % f);
  }

  const uint32_t frame_us_;
  const uint32_t frame_rem_; // what is left of the frame, in 1/pclk_hz_ of a microsecond
  const uint32_t pclk_hz_;
  uint32_t gap_nominal_us_; // two refills; 0: the gap is not measured
  // Interrupt only.
  bool anchored_     = false;
  int64_t ref_us_    = 0; // usual time of the interrupt, moved on a frame at a time
  uint64_t ref_rem_  = 0; // frame_rem_ carried over
  int ref_frac_      = 0; // eighths of a microsecond on top of it
  uint32_t learn_    = 0; // groups of frames the reference of the gap can still go up in
  int64_t base_us_   = 0; // the grid of the gap: whole frames on, never adjusted
  uint64_t base_rem_ = 0;
  int64_t prev_us_   = 0;
  uint32_t far_run_  = 0;
  uint32_t warm_     = 0;
  uint32_t stuck_    = 0; // VSYNCs in a row with a restart waiting
  uint32_t win_n_    = 0; // frames of the group so far
  int16_t win_[kGapFrames] = {}; // their gaps, in microseconds over two refills
  bool have_g0_      = false;
  int32_t g0_        = 0; // the gap with the picture in its place
  uint32_t shift_run_ = 0;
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
  std::atomic<bool> hard_{false};
  std::atomic<bool> rehome_{false};
  std::atomic<bool> fresh_done_{false};
  std::atomic<uint32_t> done_us_{0};
  std::atomic<uint32_t> gap_us_{0};
  std::atomic<uint32_t> gap_best_{0};
  std::atomic<uint32_t> gap_ref_{0};
  std::atomic<uint32_t> shifted_{0};
  std::atomic<uint32_t> hards_{0};
  // UI task only.
  bool window_open_    = false;
  uint32_t window_ms_  = 0;
  uint32_t win_frames_ = 0;
  uint32_t win_done_   = 0;
  uint32_t mismatches_ = 0;
};

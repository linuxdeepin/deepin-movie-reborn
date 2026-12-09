// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Bug-driven regression tests for seek throttling (suite: seek_throttle_ext).
//
// PMS: https://pms.uniontech.com/bug-view-384255.html
// Bug: 播放视频拖动进度条卡顿 (progress bar drag causes lag)
// Root cause: PlayerEngine::seekAbsolute() has no deduplication/throttling,
//   unlike seekForward() which has static lastElapsed dedup. During rapid
//   progress bar drag, every seekAbsolute call passes through to the backend
//   without rate limiting, causing excessive seek operations and UI lag.
//
// These tests MUST FAIL to reproduce the bug (bug is unresolved).

#include <QtTest>
#include <QTest>
#include <QDebug>
#include <gtest/gtest.h>

// Access protected members _state and _current to set up controlled test env.
#define protected public
#define private public
#include "player_engine.h"
#include "player_backend.h"
#undef protected
#undef private

#include "application.h"
#include "player_widget.h"

using namespace dmr;

// ---------------------------------------------------------------------------
// Minimal mock backend that counts seekAbsolute calls.
// Extends Backend (QWidget) — all pure virtuals are no-op stubs.
// ---------------------------------------------------------------------------
class CountSeekBackend : public Backend
{
public:
    int seekAbsoluteCallCount = 0;
    int lastSeekPos = -1;

    CountSeekBackend() : Backend(nullptr)
    {
        _state = PlayState::Playing;
    }
    ~CountSeekBackend() override = default;

    void seekAbsolute(int pos) override
    {
        seekAbsoluteCallCount++;
        lastSeekPos = pos;
    }

    bool isPlayable() const override { return true; }
    QSize videoSize() const override { return QSize(640, 480); }
    const PlayingMovieInfo &playingMovieInfo() override { return _info; }
    void setPlaySpeed(double) override {}
    void savePlaybackPosition() override {}
    void updateSubStyle(const QString &, int) override {}
    void setSubCodepage(const QString &) override {}
    QString subCodepage() override { return {}; }
    void addSubSearchPath(const QString &) override {}
    void firstInit() override {}
    bool loadSubtitle(const QFileInfo &) override { return false; }
    void toggleSubtitle() override {}
    bool isSubVisible() override { return false; }
    void selectSubtitle(int) override {}
    void selectTrack(int) override {}
    void setSubDelay(double) override {}
    double subDelay() const override { return 0.0; }
    int aid() const override { return 0; }
    int sid() const override { return 0; }
    void changeSoundMode(SoundMode) override {}
    int volume() const override { return 50; }
    bool muted() const override { return false; }
    void setVideoAspect(double) override {}
    double videoAspect() const override { return 0.0; }
    int videoRotation() const override { return 0; }
    void setVideoRotation(int) override {}
    QImage takeScreenshot() override { return {}; }
    void burstScreenshot() override {}
    void stopBurstScreenshot() override {}
    QVariant getProperty(const QString &) override { return {}; }
    void setProperty(const QString &, const QVariant &) override {}
    void nextFrame() override {}
    void previousFrame() override {}
    void makeCurrent() override {}
    void changehwaccelMode(hwaccelMode) override {}
    void play() override {}
    void pauseResume() override {}
    void stop() override {}
    void seekForward(int) override {}
    void seekBackward(int) override {}
    void volumeUp() override {}
    void volumeDown() override {}
    void changeVolume(int) override {}
    void toggleMute() override {}
    void setMute(bool) override {}

private:
    PlayingMovieInfo _info;
};

// ---------------------------------------------------------------------------
// Helper: obtain the shared engine from the test application.
// ---------------------------------------------------------------------------
static PlayerEngine *ste_engine()
{
    Platform_MainWindow *w = dApp->getMainWindow();
    return w ? w->engine() : nullptr;
}

// ===========================================================================
// PMS: https://pms.uniontech.com/bug-view-384255.html
//
// BUG384255_SeekAbsolute_NoDedupDuringRapidCalls
//
// When the user drags the progress bar, seekAbsolute is called rapidly with
// the same or nearby positions. PlayerEngine::seekForward() has a dedup
// mechanism (static int lastElapsed — skips when elapsed unchanged), but
// seekAbsolute() has NO such dedup. Every call passes straight through to
// the backend, causing excessive seek operations and UI stutter.
//
// This test verifies that consecutive seekAbsolute calls with the same
// position are deduplicated (backend called at most once). It FAILS because
// no deduplication exists — the backend is called for every invocation.
// ===========================================================================
TEST(seek_throttle_ext, BUG384255_SeekAbsolute_NoDedupDuringRapidCalls)
{
    PlayerEngine *e = ste_engine();
    ASSERT_TRUE(e != nullptr);

    // Save original state so shared engine is not corrupted for later suites.
    PlayerEngine::CoreState origState = e->_state;
    Backend *origCurrent = e->_current;

    CountSeekBackend mockBackend;

    // Simulate active playback with our counting backend.
    e->_state = PlayerEngine::CoreState::Playing;
    e->_current = &mockBackend;

    const int testPos = 50;

    // Simulate rapid progress bar drag: 10 consecutive seekAbsolute calls
    // with the same position (as happens when the slider emits sliderMoved
    // or release events in quick succession during a drag).
    for (int i = 0; i < 10; ++i) {
        e->seekAbsolute(testPos);
    }

    // Restore original engine state immediately to avoid side effects.
    e->_state = origState;
    e->_current = origCurrent;

    // EXPECT: seekAbsolute should deduplicate consecutive calls with the
    // same position (at most 1 backend call), mirroring seekForward's
    // lastElapsed dedup logic.
    //
    // ACTUAL: no deduplication — backend is called 10 times.
    // This assertion FAILS, reproducing the bug.
    EXPECT_LE(mockBackend.seekAbsoluteCallCount, 1)
        << "seekAbsolute should deduplicate consecutive calls with the same "
        << "position, but backend was called "
        << mockBackend.seekAbsoluteCallCount << " times";
}

// ===========================================================================
// PMS: https://pms.uniontech.com/bug-view-384255.html
//
// BUG384255_SeekAbsolute_NoThrottleOnRapidPositionChanges
//
// During a progress bar drag, the position changes rapidly. Even with
// different positions, seekAbsolute should throttle to avoid flooding the
// backend with seek requests. A proper throttle would coalesce rapid seeks
// to the latest position.
//
// This test verifies that rapid seekAbsolute calls with different positions
// are throttled (backend called at most 2 times for 10 calls). It FAILS
// because no throttling exists.
// ===========================================================================
TEST(seek_throttle_ext, BUG384255_SeekAbsolute_NoThrottleOnRapidPositionChanges)
{
    PlayerEngine *e = ste_engine();
    ASSERT_TRUE(e != nullptr);

    PlayerEngine::CoreState origState = e->_state;
    Backend *origCurrent = e->_current;

    CountSeekBackend mockBackend;

    e->_state = PlayerEngine::CoreState::Playing;
    e->_current = &mockBackend;

    // Simulate rapid progress bar drag with changing positions.
    for (int i = 0; i < 10; ++i) {
        e->seekAbsolute(i * 10);
    }

    e->_state = origState;
    e->_current = origCurrent;

    // EXPECT: rapid seekAbsolute calls with different positions should be
    // throttled (at most 2 backend calls for 10 rapid calls), so the
    // backend is not flooded with seek requests during drag.
    //
    // ACTUAL: no throttling — backend is called 10 times.
    // This assertion FAILS, reproducing the bug.
    EXPECT_LE(mockBackend.seekAbsoluteCallCount, 2)
        << "seekAbsolute should throttle rapid calls during drag, but "
        << "backend was called " << mockBackend.seekAbsoluteCallCount
        << " times for 10 rapid calls";
}

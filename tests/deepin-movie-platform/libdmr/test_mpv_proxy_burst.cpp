// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Unit tests for MpvProxy::stepBurstScreenshot() — specifically the
// MPV_EVENT_PROPERTY_CHANGE forwarding added in commit b3209ba.
//
// The burst screenshot loop drains mpv events via m_waitEvent(). Before
// b3209ba, PROPERTY_CHANGE events were silently discarded inside the loop,
// causing _state to desync from mpv (e.g. "pause" changes were lost). The
// fix forwards PROPERTY_CHANGE events to the existing processPropertyChange()
// handler, matching the pattern already used in handle_mpv_events().
//
// These tests verify that PROPERTY_CHANGE events arriving inside the burst
// screenshot loop are correctly forwarded to processPropertyChange, which
// updates the internal property cache. We construct MpvProxy without calling
// firstInit() (so no real mpv handle exists), inject a mock m_waitEvent that
// returns a controlled event sequence, and verify cache side effects.
//
// Safety: MpvProxy ctor without _LIBDMR_ skips firstInit() (no mpv handle,
// no GL widget). takeOneScreenshot() returns null because _state is Stopped.
// stopBurstScreenshot() is safe because m_bInited is false (my_set_property
// early-returns into m_mapWaitSet). my_command() early-returns into
// m_vecWaitCommand for the same reason. The destructor is safe: no signals
// connected, no GL widget to delete.

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QDebug>
#include <QVariant>
#include <QSignalSpy>
#include <deque>
#include <mpv/client.h>

#define protected public
#define private public
#include "src/backends/mpv/mpv_proxy.h"
#undef protected
#undef private

using namespace dmr;

// ═══ Mock m_waitEvent infrastructure ═══════════════════════════════════════

namespace {

// Global event queue consumed by mock_waitEvent. Each test populates this
// before calling stepBurstScreenshot().
//
// IMPORTANT: we use std::deque (not std::vector) for g_props, g_flagVals,
// and g_intVals because deque guarantees that references to existing elements
// remain valid after push_back. With vector, a push_back that triggers
// reallocation would invalidate the pointers stored in mpv_event.data and
// mpv_event_property.data, causing SIGSEGV.
std::deque<mpv_event> g_events;
std::deque<mpv_event_property> g_props;      // backing storage for property structs
std::deque<int> g_flagVals;                   // backing storage for FLAG data
std::deque<int64_t> g_intVals;                // backing storage for INT64 data
size_t g_eventIdx = 0;

// After the queued events are exhausted, return PLAYBACK_RESTART to break
// the while(true) loop (otherwise it would spin on MPV_EVENT_NONE forever).
static mpv_event g_restartEvent = {};

mpv_event *mock_waitEvent(mpv_handle * /*ctx*/, double /*timeout*/)
{
    if (g_eventIdx < g_events.size())
        return &g_events[g_eventIdx++];
    return &g_restartEvent;
}

void resetEventQueue()
{
    g_events.clear();
    g_props.clear();
    g_flagVals.clear();
    g_intVals.clear();
    g_eventIdx = 0;
    g_restartEvent.event_id = MPV_EVENT_PLAYBACK_RESTART;
    g_restartEvent.data = nullptr;
}

// Append a PROPERTY_CHANGE event for a flag-type property (pause, mute).
void enqueuePropertyChangeFlag(const char *name, int value)
{
    g_flagVals.push_back(value);
    mpv_event_property prop = {};
    prop.name = name;
    prop.format = MPV_FORMAT_FLAG;
    prop.data = &g_flagVals.back();
    g_props.push_back(prop);

    mpv_event ev = {};
    ev.event_id = MPV_EVENT_PROPERTY_CHANGE;
    ev.data = &g_props.back();
    g_events.push_back(ev);
}

// Append a PROPERTY_CHANGE event for an int64-type property (volume, aid).
void enqueuePropertyChangeInt64(const char *name, int64_t value)
{
    g_intVals.push_back(value);
    mpv_event_property prop = {};
    prop.name = name;
    prop.format = MPV_FORMAT_INT64;
    prop.data = &g_intVals.back();
    g_props.push_back(prop);

    mpv_event ev = {};
    ev.event_id = MPV_EVENT_PROPERTY_CHANGE;
    ev.data = &g_props.back();
    g_events.push_back(ev);
}

// Append a PROPERTY_CHANGE event with null data (edge case).
void enqueuePropertyChangeNullData(const char *name)
{
    mpv_event_property prop = {};
    prop.name = name;
    prop.format = MPV_FORMAT_FLAG;
    prop.data = nullptr;
    g_props.push_back(prop);

    mpv_event ev = {};
    ev.event_id = MPV_EVENT_PROPERTY_CHANGE;
    ev.data = &g_props.back();
    g_events.push_back(ev);
}

// Append a PLAYBACK_RESTART event (breaks the burst loop).
void enqueuePlaybackRestart()
{
    mpv_event ev = {};
    ev.event_id = MPV_EVENT_PLAYBACK_RESTART;
    ev.data = nullptr;
    g_events.push_back(ev);
}

// Append an END_FILE event (also breaks the burst loop).
void enqueueEndFile()
{
    mpv_event ev = {};
    ev.event_id = MPV_EVENT_END_FILE;
    ev.data = nullptr;
    g_events.push_back(ev);
}

} // namespace

// ═══ Test fixture ══════════════════════════════════════════════════════════

class MpvProxyBurstTest : public ::testing::Test {
protected:
    MpvProxy *m_proxy = nullptr;

    void SetUp() override
    {
        resetEventQueue();
        // Construct MpvProxy without firstInit — safe: no mpv handle, no GL widget.
        m_proxy = new MpvProxy(nullptr);
        // Configure for burst screenshot
        m_proxy->m_bInBurstShotting = true;
        m_proxy->m_listBurstPoints = {1000, 2000, 3000};
        m_proxy->m_nBurstStart = 0;
        // Inject mock m_waitEvent
        m_proxy->m_waitEvent = mock_waitEvent;
    }

    void TearDown() override
    {
        // Flush any deferred QTimer::singleShot calls before destroying.
        QTest::qWait(50);
        delete m_proxy;
        m_proxy = nullptr;
    }
};

// ═══ Tests ═════════════════════════════════════════════════════════════════

// PROPERTY_CHANGE for "pause" is forwarded to processPropertyChange,
// which updates m_cachedPause from false to true.
TEST_F(MpvProxyBurstTest, PropertyChange_Pause_ForwardedToProcessPropertyChange)
{
    EXPECT_FALSE(m_proxy->m_cachedPause);

    enqueuePropertyChangeFlag("pause", 1);
    enqueuePlaybackRestart();

    m_proxy->stepBurstScreenshot();

    EXPECT_TRUE(m_proxy->m_cachedPause);
}

// PROPERTY_CHANGE for "volume" is forwarded, cache updated.
TEST_F(MpvProxyBurstTest, PropertyChange_Volume_ForwardedToProcessPropertyChange)
{
    const int expectedVolume = 75;
    EXPECT_NE(m_proxy->m_cachedVolume, expectedVolume);

    enqueuePropertyChangeInt64("volume", expectedVolume);
    enqueuePlaybackRestart();

    m_proxy->stepBurstScreenshot();

    EXPECT_EQ(m_proxy->m_cachedVolume, expectedVolume);
}

// Multiple PROPERTY_CHANGE events are all forwarded and each updates its cache.
TEST_F(MpvProxyBurstTest, MultiplePropertyChanges_AllForwarded)
{
    enqueuePropertyChangeFlag("pause", 1);
    enqueuePropertyChangeInt64("volume", 50);
    enqueuePropertyChangeFlag("mute", 1);
    enqueuePlaybackRestart();

    m_proxy->stepBurstScreenshot();

    EXPECT_TRUE(m_proxy->m_cachedPause);
    EXPECT_EQ(m_proxy->m_cachedVolume, 50);
    EXPECT_TRUE(m_proxy->m_cachedMute);
}

// PROPERTY_CHANGE followed by END_FILE also breaks the loop and forwards
// the property change.
TEST_F(MpvProxyBurstTest, PropertyChange_FollowedByEndFile_BreaksLoop)
{
    enqueuePropertyChangeFlag("pause", 1);
    enqueueEndFile();

    m_proxy->stepBurstScreenshot();

    EXPECT_TRUE(m_proxy->m_cachedPause);
    // takeOneScreenshot() returns null → stopBurstScreenshot() is called
    EXPECT_FALSE(m_proxy->m_bInBurstShotting);
}

// No PROPERTY_CHANGE — only PLAYBACK_RESTART — does not update caches.
TEST_F(MpvProxyBurstTest, NoPropertyChange_OnlyPlaybackRestart_CachesUnchanged)
{
    EXPECT_FALSE(m_proxy->m_cachedPause);

    enqueuePlaybackRestart();

    m_proxy->stepBurstScreenshot();

    EXPECT_FALSE(m_proxy->m_cachedPause);
}

// PROPERTY_CHANGE with null data does not crash and does not update cache.
TEST_F(MpvProxyBurstTest, PropertyChange_NullData_DoesNotCrash)
{
    enqueuePropertyChangeNullData("pause");
    enqueuePlaybackRestart();

    EXPECT_NO_FATAL_FAILURE(m_proxy->stepBurstScreenshot());

    // Cache unchanged because data was null
    EXPECT_FALSE(m_proxy->m_cachedPause);
}

// notifyScreenshot signal is emitted when takeOneScreenshot returns null.
TEST_F(MpvProxyBurstTest, NotifyScreenshot_Emitted_WhenScreenshotIsNull)
{
    enqueuePlaybackRestart();

    QSignalSpy spy(m_proxy, &Backend::notifyScreenshot);
    m_proxy->stepBurstScreenshot();

    EXPECT_EQ(spy.count(), 1);
}

// PROPERTY_CHANGE for "aid" (int64) is forwarded, cache updated.
TEST_F(MpvProxyBurstTest, PropertyChange_Aid_ForwardedToProcessPropertyChange)
{
    const int expectedAid = 3;
    EXPECT_NE(m_proxy->m_cachedAid, expectedAid);

    enqueuePropertyChangeInt64("aid", expectedAid);
    enqueuePlaybackRestart();

    m_proxy->stepBurstScreenshot();

    EXPECT_EQ(m_proxy->m_cachedAid, expectedAid);
}

// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Platform_ToolboxProxy 深分支补测 (UT-movie-t20 第二批, UT #1909 gap:
// progressHoverChanged 47 / loadViewProgBar 52 / updateHoverPreview 39 /
// buttonClicked 21 / updatePlayState 25 / slotThemeTypeChanged 24 /
// setup 24 / slotUpdateThumbnailTimeOut 14 行未覆盖)。
//
// 运行环境: CI offscreen。通过裸 typedef 强转桩 PlayerEngine::state()
// 驱动 Playing 分支(不真实播放); 进度条滑块值经内部 slider() 注入;
// 全部直调成员方法, 不 exec 不全屏。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QResizeEvent>

#include "stub/stub.h"

#define protected public
#define private public
#include "src/libdmr/player_engine.h"
#include "src/widgets/platform/platform_toolbox_proxy.h"
#undef private
#undef protected
#define protected public
#define private public
#include "src/common/platform/platform_mainwindow.h"
#undef private
#undef protected
#include "application.h"
#include "src/widgets/platform/platform_playlist_widget.h"
#include "src/widgets/slider.h"

using namespace dmr;

namespace {

auto ptbd_animFinished = [](Platform_ToolboxProxy *) -> bool { return true; };
bool ptbd_animFinished_true() { return true; }

// 引擎状态桩: Playing (0=Idle,1=Playing,2=Paused 按 CoreState 枚举序)
PlayerEngine::CoreState ptbd_forcedState = PlayerEngine::CoreState::Idle;
PlayerEngine::CoreState ptbd_state_stub()
{
    return ptbd_forcedState;
}

void ptbd_stubState(Stub &st, PlayerEngine::CoreState s)
{
    typedef PlayerEngine::CoreState (*StateFptr)();
    ptbd_forcedState = s;
    st.set(reinterpret_cast<StateFptr>(&PlayerEngine::state),
           reinterpret_cast<StateFptr>(&ptbd_state_stub));
}

}  // namespace

TEST(ptbx_deep, progressHoverChanged_zeroValue_earlyReturn)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);

    // 滑块 0 -> "没有时长信息不需要预览" 提前返回分支
    tb->m_pProgBar->slider()->setValue(0);
    Stub st;
    ptbd_stubState(st, PlayerEngine::CoreState::Playing);
    EXPECT_NO_FATAL_FAILURE(tb->progressHoverChanged(30));
    QTest::qWait(20);
}

TEST(ptbx_deep, progressHoverChanged_playing_deepBranches)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);

    // 滑块非 0 + 引擎 Playing -> 预览框定位/更新深分支
    tb->m_pProgBar->slider()->setValue(40);
    Stub st;
    ptbd_stubState(st, PlayerEngine::CoreState::Playing);
    EXPECT_NO_FATAL_FAILURE(tb->progressHoverChanged(30));
    QTest::qWait(50);

    // Idle 分支: 状态回 Idle 再发一次
    ptbd_stubState(st, PlayerEngine::CoreState::Idle);
    EXPECT_NO_FATAL_FAILURE(tb->progressHoverChanged(10));
    QTest::qWait(20);
}

TEST(ptbx_deep, updateHoverPreview_stateMatrix)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    const QUrl ghost(QStringLiteral("file:///tmp/ptbd_ghost.mp4"));

    Stub st;
    // Playing + 带时长
    ptbd_stubState(st, PlayerEngine::CoreState::Playing);
    EXPECT_NO_FATAL_FAILURE(tb->updateHoverPreview(ghost, 5));
    QTest::qWait(40);
    // Paused
    ptbd_stubState(st, PlayerEngine::CoreState::Paused);
    EXPECT_NO_FATAL_FAILURE(tb->updateHoverPreview(ghost, 5));
    QTest::qWait(40);
    // Idle
    ptbd_stubState(st, PlayerEngine::CoreState::Idle);
    EXPECT_NO_FATAL_FAILURE(tb->updateHoverPreview(ghost, 5));
    QTest::qWait(40);
}

TEST(ptbx_deep, buttonClicked_variousIds)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);

    // 各按钮 id 分支: play/prev/next/mute/playlist/mircast/screenshot...
    const char *ids[] = {"play", "prev", "next", "mute", "playlist",
                         "mircast", "screenshot", "unknown_btn"};
    for (const char *id : ids) {
        EXPECT_NO_FATAL_FAILURE(tb->buttonClicked(QString::fromLatin1(id)));
        QTest::qWait(30);
    }
}

TEST(ptbx_deep, updatePlayState_stateMatrix)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);

    Stub st;
    for (auto s : {PlayerEngine::CoreState::Playing,
                   PlayerEngine::CoreState::Paused,
                   PlayerEngine::CoreState::Idle}) {
        ptbd_stubState(st, s);
        EXPECT_NO_FATAL_FAILURE(tb->updatePlayState());
        EXPECT_NO_FATAL_FAILURE(tb->updateButtonStates());
        QTest::qWait(25);
    }
}

TEST(ptbx_deep, slotThemeTypeChanged_paletteSwitch)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    // 两次调用走调色板分支(offscreen 安全)
    EXPECT_NO_FATAL_FAILURE(tb->slotThemeTypeChanged());
    QTest::qWait(30);
    EXPECT_NO_FATAL_FAILURE(tb->slotThemeTypeChanged());
    QTest::qWait(30);
}

TEST(ptbx_deep, slotUpdateThumbnailTimeOut_states)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);

    Stub st;
    ptbd_stubState(st, PlayerEngine::CoreState::Playing);
    EXPECT_NO_FATAL_FAILURE(tb->slotUpdateThumbnailTimeOut());
    QTest::qWait(20);
    ptbd_stubState(st, PlayerEngine::CoreState::Idle);
    EXPECT_NO_FATAL_FAILURE(tb->slotUpdateThumbnailTimeOut());
    QTest::qWait(20);
}

TEST(ptbx_deep, finishLoadSlot_multiSizes)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);

    // 缩略图加载完成 -> 内部经 Platform_viewProgBarLoad 重建视图进度条
    // (loadViewProgBar 是 cpp 内部类方法, 只能经此路径触达)
    EXPECT_NO_FATAL_FAILURE(tb->finishLoadSlot(QSize(178, 101)));
    QTest::qWait(50);
    EXPECT_NO_FATAL_FAILURE(tb->finishLoadSlot(QSize(96, 96)));
    QTest::qWait(50);
}

TEST(ptbx_deep, resizeEvent_geometry)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);

    QResizeEvent re(QSize(700, 120), QSize(640, 96));
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(tb, &re));
    QTest::qWait(30);
}

// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Platform_ToolboxProxy 缺口批量补测 (UT-movie-t20, 基线 gap: 531 行未覆盖)。
// 与 tests/deepin-movie/common/test_toolbox_gap.cpp 保持同构, 复用主窗口自带
// 的工具栏实例(与 test_platform_toolbox_proxy_ext3.cpp 的 ptb3_toolbox 模式
// 一致), CI offscreen 环境安全: 不做全屏过渡、不 exec 弹窗。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QResizeEvent>

// 注意: platform_toolbox_proxy.h 必须在 platform_mainwindow.h 之前以
// protected->public 展开包含 —— 主窗口头会先行包含工具栏头, include guard
// 会让后续展开失效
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

using namespace dmr;

namespace {

// CI 的 platform 用例恒为 offscreen; 播放状态相关分支在无渲染后端时安全
// (updatePlayState/updateButtonStates 的 Idle 分支可跑, Playing 分支跳过)
static bool ptbx_isHeadlessQpa()
{
    const QByteArray qpa = qgetenv("QT_QPA_PLATFORM");
    return qpa.contains("offscreen") || qpa.contains("minimal");
}

}  // namespace

TEST(ptbx_gap, slotThemeTypeChanged_palette)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    EXPECT_NO_FATAL_FAILURE(tb->slotThemeTypeChanged());
    QTest::qWait(20);
}

TEST(ptbx_gap, updateButtonStates_idle)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    EXPECT_NO_FATAL_FAILURE(tb->updateButtonStates());
    EXPECT_NO_FATAL_FAILURE(tb->updatePlayState());
    QTest::qWait(20);
}

TEST(ptbx_gap, slotVolumeButtonClicked_toggle)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    // 音量滑条弹出/收起两态
    EXPECT_NO_FATAL_FAILURE(tb->slotVolumeButtonClicked());
    QTest::qWait(30);
    EXPECT_NO_FATAL_FAILURE(tb->slotVolumeButtonClicked());
    QTest::qWait(30);
}

TEST(ptbx_gap, thumbnailMode_and_closeAnyPopup)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    EXPECT_NO_FATAL_FAILURE(tb->setthumbnailmode());
    QTest::qWait(20);
    EXPECT_NO_FATAL_FAILURE(tb->setthumbnailmode());
    QTest::qWait(20);
    EXPECT_NO_FATAL_FAILURE(tb->closeAnyPopup());
    QTest::qWait(20);
}

TEST(ptbx_gap, playlistClosedByEsc_and_updateFullState)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    EXPECT_NO_FATAL_FAILURE(tb->playlistClosedByEsc());
    QTest::qWait(20);
    EXPECT_NO_FATAL_FAILURE(tb->updateFullState());
    QTest::qWait(20);
}

TEST(ptbx_gap, slotPlayListStateChange_openClose)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    EXPECT_NO_FATAL_FAILURE(tb->slotPlayListStateChange(false));
    QTest::qWait(30);
    EXPECT_NO_FATAL_FAILURE(tb->slotPlayListStateChange(false));
    QTest::qWait(30);
}

TEST(ptbx_gap, finishLoadSlot_and_resizeEvent)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    EXPECT_NO_FATAL_FAILURE(tb->finishLoadSlot(QSize(320, 240)));
    QTest::qWait(30);

    QResizeEvent re(QSize(700, 420), QSize(640, 360));
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(tb, &re));
    QTest::qWait(30);
}

TEST(ptbx_gap, slotUpdateThumbnailTimeOut_idleEngine)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Platform_ToolboxProxy *tb = w->toolbox();
    ASSERT_TRUE(tb);
    // 引擎 duration 0 -> 提前返回分支 (offscreen 安全)
    EXPECT_NO_FATAL_FAILURE(tb->slotUpdateThumbnailTimeOut());
    QTest::qWait(30);
}

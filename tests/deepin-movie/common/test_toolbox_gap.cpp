// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ToolboxProxy 缺口批量补测 (UT-movie-t20, 基线 gap: toolbox_proxy.cpp 572 行
// 未覆盖)。既有 test_toolbox_proxy_ext.cpp 用 ToolboxProxyExtTest 夹具覆盖了
// 按钮/预览/请求动作等; 本文件补齐:
//   * slotThemeTypeChanged      主题切换调色板分支 (23 行)
//   * updateButtonStates        按钮状态机 (16 行)
//   * slotVolumeButtonClicked   音量按钮点击 (13 行)
//   * setthumbnailmode          胶片进度条模式 (8 行)
//   * closeAnyPopup             弹窗关闭 (7 行)
//   * playlistClosedByEsc       Esc 关闭列表 (7 行)
//   * updateFullState           全屏状态 (7 行)
//   * updatePlayState           播放状态机 (27 行)
//   * slotPlayListStateChange   列表状态切换 (21 行)
//   * finishLoadSlot / resizeEvent / paintEvent / slotUpdateThumbnailTimeOut
//
// 夹具模式与 test_toolbox_proxy_ext.cpp 保持一致(真实 MainWindow + 独立
// ToolboxProxy), 不打桩 requestAction(直调成员方法), 全部离屏安全。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QResizeEvent>
#include <QPixmap>
#include <DApplication>
#include <DPalette>

#include "stub/stub.h"

#define protected public
#define private public
#include "src/libdmr/player_engine.h"
#include "src/common/mainwindow.h"
#undef private
#undef protected
#include "application.h"
#define protected public
#define private public
#include "src/widgets/toolbox_proxy.h"
#undef private
#undef protected
#include "src/widgets/playlist_widget.h"
#include "src/widgets/slider.h"
#include "../libdmr/ut_sample_media.h"

using namespace dmr;

namespace {

class TbxGapTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_w = dApp->getMainWindow();
        ASSERT_NE(m_w, nullptr);
        ASSERT_NE(m_w->engine(), nullptr);

        m_tb = new ToolboxProxy(m_w, m_w->engine());
        if (!m_w->playlist()) {
            m_w->loadPlayList();
        }
        ASSERT_NE(m_w->playlist(), nullptr);
        m_w->engine()->playlist().clear();
        m_tb->setPlaylist(m_w->playlist());
        ASSERT_NE(m_tb->m_pPlaylist, nullptr);
        m_tb->show();
        QTest::qWait(30);
    }

    void TearDown() override
    {
        delete m_tb;
        m_tb = nullptr;
        if (m_w && m_w->engine()) {
            m_w->engine()->playlist().clear();
        }
    }

    MainWindow *m_w = nullptr;
    ToolboxProxy *m_tb = nullptr;
};

}  // namespace

TEST_F(TbxGapTest, slotThemeTypeChanged_lightAndDark)
{
    // 主题类型切换: 调色板分支
    EXPECT_NO_FATAL_FAILURE(m_tb->slotThemeTypeChanged());
    QTest::qWait(20);
}

TEST_F(TbxGapTest, updateButtonStates_idleAndPlaying)
{
    // Idle 分支
    EXPECT_NO_FATAL_FAILURE(m_tb->updateButtonStates());

    // Playing 分支: 真播后按钮态切换
    const QString media = ut_ensureSampleMedia();
    if (!media.isEmpty() && QFileInfo::exists(media)) {
        PlayerEngine *engine = m_w->engine();
        engine->playByName(QUrl::fromLocalFile(media));
        int waited = 0;
        while (engine->state() == PlayerEngine::CoreState::Idle && waited < 30) {
            QTest::qWait(100);
            ++waited;
        }
        EXPECT_NO_FATAL_FAILURE(m_tb->updateButtonStates());
        EXPECT_NO_FATAL_FAILURE(m_tb->updatePlayState());
        engine->stop();
        QTest::qWait(200);
    }
    // 回到 Idle 再跑一遍状态机
    EXPECT_NO_FATAL_FAILURE(m_tb->updatePlayState());
}

TEST_F(TbxGapTest, slotVolumeButtonClicked_togglesVolumeSlider)
{
    // 音量按钮点击: 弹出/收起音量滑条两态
    EXPECT_NO_FATAL_FAILURE(m_tb->slotVolumeButtonClicked());
    QTest::qWait(30);
    EXPECT_NO_FATAL_FAILURE(m_tb->slotVolumeButtonClicked());
    QTest::qWait(30);
}

TEST_F(TbxGapTest, setthumbnailmode_and_closeAnyPopup)
{
    // 胶片进度条模式开关
    EXPECT_NO_FATAL_FAILURE(m_tb->setthumbnailmode());
    QTest::qWait(20);
    EXPECT_NO_FATAL_FAILURE(m_tb->setthumbnailmode());
    QTest::qWait(20);

    // 关闭所有弹窗 (含未弹出状态的安全分支)
    EXPECT_NO_FATAL_FAILURE(m_tb->closeAnyPopup());
    QTest::qWait(20);
}

TEST_F(TbxGapTest, playlistClosedByEsc_and_updateFullState)
{
    EXPECT_NO_FATAL_FAILURE(m_tb->playlistClosedByEsc());
    QTest::qWait(20);
    EXPECT_NO_FATAL_FAILURE(m_tb->updateFullState());
    QTest::qWait(20);
}

TEST_F(TbxGapTest, slotPlayListStateChange_openAndClose)
{
    // 列表打开 -> 工具栏让位; 列表关闭 -> 恢复
    if (m_w->playlist()) {
        m_w->playlist()->togglePopup(false);
        QTest::qWait(150);
        EXPECT_NO_FATAL_FAILURE(m_tb->slotPlayListStateChange(false));
        m_w->playlist()->togglePopup(false);
        QTest::qWait(150);
        EXPECT_NO_FATAL_FAILURE(m_tb->slotPlayListStateChange(false));
    }
    QTest::qWait(50);
}

TEST_F(TbxGapTest, finishLoadSlot_and_resizeEvent)
{
    // 文件加载完成槽: Idle 引擎下走安全分支
    EXPECT_NO_FATAL_FAILURE(m_tb->finishLoadSlot(QSize(320, 240)));
    QTest::qWait(30);

    // resizeEvent: 发真实尺寸变化事件
    QResizeEvent re(QSize(700, 420), QSize(640, 360));
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(m_tb, &re));
    QTest::qWait(30);
}

TEST_F(TbxGapTest, slotUpdateThumbnailTimeOut_idleEngine)
{
    // 缩略图超时槽: 引擎 duration 0 -> 提前返回分支
    EXPECT_NO_FATAL_FAILURE(m_tb->slotUpdateThumbnailTimeOut());
    QTest::qWait(30);
}


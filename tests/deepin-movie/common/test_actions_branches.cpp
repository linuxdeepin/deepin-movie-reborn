// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ActionFactory 分支补测 (UT-movie-t20, 基线 gap):
//   * titlebarMenu pad 系统分支 (46 行: 播放模式/画面/倍速三组子菜单构建)
//   * mainContextMenu 无 MPV 分支 (49 行: 完整右键菜单构建)
// 既有 test_actions.cpp 覆盖 isPadSystem=false 的 titlebarMenu 与
// isMpvExists=true 的 mainContextMenu, 本文件只补对侧分支。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QMenu>

#include "stub/stub.h"

#define protected public
#define private public
#include "src/libdmr/compositing_manager.h"
#undef private
#undef protected
#include "application.h"
#include "src/common/actions.h"

using namespace dmr;

namespace {

bool ut_actb_isPadSystem_true()
{
    return true;
}

bool ut_actb_isMpvExists_false()
{
    return false;
}

}  // namespace

TEST(actions_branches, titlebarMenu_padSystemBranch)
{
    ActionFactory &af = ActionFactory::get();

    Stub stub;
    typedef bool (*PadFptr)();
    stub.set(reinterpret_cast<PadFptr>(&CompositingManager::isPadSystem),
             reinterpret_cast<PadFptr>(&ut_actb_isPadSystem_true));

    // pad 分支: 播放模式/画面/倍速三组子菜单全量构建
    DMenu *menu = af.titlebarMenu();
    ASSERT_NE(menu, nullptr);
    EXPECT_STREQ(menu->objectName().toUtf8().constData(), "TitlebarMenu");
    EXPECT_GT(menu->actions().count(), 0);

    // frameMenuEnable / playSpeedMenuEnable 信号连接已注册, 发信号走 lambda
    emit af.frameMenuEnable(true);
    emit af.playSpeedMenuEnable(true);
    emit af.frameMenuEnable(false);
    emit af.playSpeedMenuEnable(false);
    QTest::qWait(30);

    stub.reset(reinterpret_cast<PadFptr>(&CompositingManager::isPadSystem));
}

TEST(actions_branches, mainContextMenu_nonMpvBranch)
{
    ActionFactory &af = ActionFactory::get();

    Stub stub;
    typedef bool (*MpvFptr)();
    stub.set(reinterpret_cast<MpvFptr>(&CompositingManager::isMpvExists),
             reinterpret_cast<MpvFptr>(&ut_actb_isMpvExists_false));

    // 无 MPV 分支: 打开/视图/播放模式/倍速/截图/列表/信息全量菜单构建
    DMenu *menu = af.mainContextMenu();
    ASSERT_NE(menu, nullptr);
    EXPECT_GT(menu->actions().count(), 3);

    stub.reset(reinterpret_cast<MpvFptr>(&CompositingManager::isMpvExists));

    // findActionsByKind: 已注册动作的查找 (3 行缺口)
    const QList<QAction *> acts =
        af.findActionsByKind(ActionFactory::ActionKind::TogglePlaylist);
    EXPECT_FALSE(acts.isEmpty());
}

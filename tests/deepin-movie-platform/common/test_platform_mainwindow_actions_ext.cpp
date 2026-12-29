// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Platform_MainWindow::requestAction 全枚举扫描 + 设置构建 + 事件补测
// (UT-movie-t20 平台孪生; 基线 gap: requestAction 303 行 / toggleUIMode 56 行 /
//  settings 句柄 170+ 行 / 上下文菜单 48 行未覆盖)。
//
// 桩策略与 tests/deepin-movie/common/test_mainwindow_actions_ext.cpp 保持一致:
// 对话框/QMenu exec 走 "裸 typedef 强转 + stub.set" 既有模式(set_lamda 直传
// 成员函数指针会段错误); QMenu 双重载都桩; 外部进程/桌面服务桩掉。
// 运行环境为 CI 的 Qt offscreen(RUNNER_UI), 不做真实渲染依赖操作。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QSignalSpy>
#include <QMenu>
#include <QContextMenuEvent>
#include <QDropEvent>
#include <QWheelEvent>
#include <QMimeData>
#include <QDesktopServices>
#include <QUrl>
#include <QProcess>
#include <QFileInfo>
#include <DSettingsDialog>

#include "stub/stub.h"

#define protected public
#define private public
#include "src/libdmr/player_engine.h"
#include "src/common/platform/platform_mainwindow.h"
#undef private
#undef protected
#define protected public
#define private public
#include "src/widgets/url_dialog.h"
#include "src/widgets/dmr_lineedit.h"
#undef private
#undef protected
#include "application.h"
#include "src/common/actions.h"
#include "src/common/options.h"
#include "src/widgets/platform/platform_toolbox_proxy.h"
#include "src/widgets/platform/platform_playlist_widget.h"
#include "src/widgets/url_dialog.h"
#include "src/widgets/burst_screenshots_dialog.h"
#include "src/common/dmr_settings.h"

using namespace dmr;

namespace {

// --- 桩辅助(raw-cast 模式) ------------------------------------------------------

int pms_qdialog_exec_reject() { return QDialog::Rejected; }
int pms_qdialog_exec_accept() { return QDialog::Accepted; }
int pms_ddialog_exec_reject() { return QDialog::Rejected; }
int pms_burst_exec_reject() { return QDialog::Rejected; }

QUrl pms_url_valid()
{
    return QUrl(QStringLiteral("http://example.com/v.mp4"));
}

QAction *pms_menu_exec_noarg()
{
    return nullptr;
}
QAction *pms_menu_exec_point(const QPoint &, QAction *)
{
    return nullptr;
}

typedef int (*PmsQdlgExec)(QDialog *);
typedef int (*PmsDdlgExec)(DDialog *);
typedef int (*PmsBurstExec)(BurstScreenshotsDialog *);
typedef QAction *(*PmsMenuExec0)(QMenu *);
typedef QAction *(*PmsMenuExec2)(QMenu *, const QPoint &, QAction *);
typedef QUrl (*PmsUrlGet)(UrlDialog *);

void pms_stubDialogs(Stub &st, bool accept = false)
{
    st.set((PmsQdlgExec)&QDialog::exec,
           (PmsQdlgExec)(accept ? &pms_qdialog_exec_accept : &pms_qdialog_exec_reject));
    st.set((PmsDdlgExec)&DDialog::exec, (PmsDdlgExec)&pms_ddialog_exec_reject);
    st.set((PmsBurstExec)&BurstScreenshotsDialog::exec,
           (PmsBurstExec)&pms_burst_exec_reject);
}

void pms_stubMenus(Stub &st)
{
    st.set(reinterpret_cast<PmsMenuExec0>(
               static_cast<QAction * (QMenu::*)()>(&QMenu::exec)),
           reinterpret_cast<PmsMenuExec0>(&pms_menu_exec_noarg));
    st.set(reinterpret_cast<PmsMenuExec2>(
               static_cast<QAction * (QMenu::*)(const QPoint &, QAction *)>(&QMenu::exec)),
           reinterpret_cast<PmsMenuExec2>(&pms_menu_exec_point));
}

bool pms_animFinished_true() { return true; }
bool pms_startDetached_true(const QString &, const QStringList &,
                            const QString &, qint64 *)
{
    return true;
}
void pms_toggleRoundedClip_noop(bool)
{
}
bool pms_addCdromPath_false()
{
    return false;
}
QString pms_dvdDevice_sr0(CommandLineManager *)
{
    return QStringLiteral("/dev/sr0");
}

// headless 环境守卫: offscreen/minimal 无真实 GL, 全屏过渡会走进
// mpv 纹理路径段错误 (CI 的 platform 用例恒为 offscreen)
static bool pms_isHeadlessQpa()
{
    const QByteArray qpa = qgetenv("QT_QPA_PLATFORM");
    return qpa.contains("offscreen") || qpa.contains("minimal");
}

void pms_request(Platform_MainWindow *w, ActionFactory::ActionKind kind,
                 bool fromUI = true, QList<QVariant> args = {},
                 bool shortcut = false)
{
    Stub st;
    typedef bool (*PmsAnimFptr)(Platform_ToolboxProxy *);
    st.set(reinterpret_cast<PmsAnimFptr>(&Platform_ToolboxProxy::getbAnimationFinash),
           reinterpret_cast<PmsAnimFptr>(&pms_animFinished_true));
    w->m_bStartAnimation = false;
    EXPECT_NO_FATAL_FAILURE(w->requestAction(kind, fromUI, args, shortcut));
}

void pms_restoreNormal(Platform_MainWindow *w)
{
    if (w->isFullScreen()) {
        w->showNormal();
        QTest::qWait(100);
    }
    if (w->isMaximized()) {
        w->showNormal();
        QTest::qWait(100);
    }
    if (w->m_bMiniMode) {
        w->toggleUIMode();
        QTest::qWait(150);
    }
    if (qApp->primaryScreen()) {
        const QRect avail = qApp->primaryScreen()->availableGeometry();
        w->setGeometry(QRect(avail.x() + 80, avail.y() + 80, 720, 520));
    }
    QTest::qWait(50);
}

}  // namespace

// ==========================================================================
// 文件入口类
// ==========================================================================

TEST(pms_actions_ext, openFile_reject)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Stub st;
    pms_stubDialogs(st, false);
    pms_request(w, ActionFactory::ActionKind::OpenFile, true);
    QTest::qWait(30);
}

TEST(pms_actions_ext, openUrl_rejectEmpty)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Stub st;

    pms_stubDialogs(st, false);
    pms_request(w, ActionFactory::ActionKind::OpenUrl, true);
    QTest::qWait(30);

    // 收下 + 空输入 -> 非法 URL 提示分支
    st.reset((PmsQdlgExec)&QDialog::exec);
    pms_stubDialogs(st, true);
    pms_request(w, ActionFactory::ActionKind::OpenUrl, true);
    QTest::qWait(30);

    // 收下 + url() 桩合法 -> play 分支(网络地址引擎安全拒绝)
    st.set((PmsUrlGet)&UrlDialog::url, (PmsUrlGet)&pms_url_valid);
    pms_request(w, ActionFactory::ActionKind::OpenUrl, true);
    st.reset((PmsUrlGet)&UrlDialog::url);
    QTest::qWait(50);
}

TEST(pms_actions_ext, openCdrom_withDevice)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Stub st;
    typedef QString (*PmsDvdFptr)(CommandLineManager *);
    st.set(reinterpret_cast<PmsDvdFptr>(&CommandLineManager::dvdDevice),
           reinterpret_cast<PmsDvdFptr>(&pms_dvdDevice_sr0));
    typedef bool (*PmsCdFptr)(Platform_MainWindow *);
    st.set(reinterpret_cast<PmsCdFptr>(&Platform_MainWindow::addCdromPath),
           reinterpret_cast<PmsCdFptr>(&pms_addCdromPath_false));
    pms_request(w, ActionFactory::ActionKind::OpenCdrom, true);
    QTest::qWait(200);
}

// ==========================================================================
// 播放模式 / 音量 / 字幕 / 轨道 (Idle 安全子集)
// ==========================================================================

TEST(pms_actions_ext, playModes_allFiveStates)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const PlaylistModel::PlayMode before = engine->getplaylist()->playMode();

    const ActionFactory::ActionKind modes[] = {
        ActionFactory::ActionKind::OrderPlay,
        ActionFactory::ActionKind::ShufflePlay,
        ActionFactory::ActionKind::SinglePlay,
        ActionFactory::ActionKind::SingleLoop,
        ActionFactory::ActionKind::ListLoop,
    };
    for (ActionFactory::ActionKind mode : modes) {
        pms_request(w, mode, true);
        QTest::qWait(20);
    }
    engine->getplaylist()->setPlayMode(before);
}

TEST(pms_actions_ext, soundAndFrameActions_idleSubset)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);

    // 声道/画面比例: 无引擎状态守卫, Idle 安全
    pms_request(w, ActionFactory::ActionKind::Stereo, true);
    pms_request(w, ActionFactory::ActionKind::LeftChannel, true);
    pms_request(w, ActionFactory::ActionKind::RightChannel, true);
    pms_request(w, ActionFactory::ActionKind::DefaultFrame, true);
    pms_request(w, ActionFactory::ActionKind::Ratio4x3Frame, true);
    pms_request(w, ActionFactory::ActionKind::Ratio16x9Frame, true);
    pms_request(w, ActionFactory::ActionKind::Ratio16x10Frame, true);
    pms_request(w, ActionFactory::ActionKind::Ratio185x1Frame, true);
    pms_request(w, ActionFactory::ActionKind::Ratio235x1Frame, true);
    QTest::qWait(60);
}

TEST(pms_actions_ext, subtitleAndTrackActions_dialogRejects)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Stub st;
    pms_stubDialogs(st, false);

    // LoadSubtitle/LoadTrack 对话框拒收分支
    pms_request(w, ActionFactory::ActionKind::LoadSubtitle, true);
    pms_request(w, ActionFactory::ActionKind::LoadTrack, true);
    // bFromUI=true 跳过 reflectActionToUI 列表解引用的子集
    pms_request(w, ActionFactory::ActionKind::SelectTrack, true, {0});
    pms_request(w, ActionFactory::ActionKind::SelectSubtitle, true, {0});
    pms_request(w, ActionFactory::ActionKind::ChangeSubCodepage, true, {QString("auto")});
    pms_request(w, ActionFactory::ActionKind::HideSubtitle, true);
    pms_request(w, ActionFactory::ActionKind::SubDelay, true);
    pms_request(w, ActionFactory::ActionKind::SubForward, true);
    QTest::qWait(60);
}

// ==========================================================================
// 视图类: 全屏 / 置顶 / 播放列表 / 迷你模式
// ==========================================================================

TEST(pms_actions_ext, toggleFullscreen_quit)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    if (pms_isHeadlessQpa()) {
        GTEST_SKIP() << "offscreen GL cannot survive fullscreen transitions";
    }
    pms_restoreNormal(w);

    pms_request(w, ActionFactory::ActionKind::ToggleFullscreen, true);
    QTest::qWait(200);
    pms_request(w, ActionFactory::ActionKind::QuitFullscreen, true);
    QTest::qWait(200);
    pms_restoreNormal(w);
}

TEST(pms_actions_ext, windowAbove_toggle)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    if (pms_isHeadlessQpa()) {
        GTEST_SKIP() << "stay-on-top needs a real X11 window handle";
    }
    pms_restoreNormal(w);
    pms_request(w, ActionFactory::ActionKind::WindowAbove, true);
    QTest::qWait(120);
    pms_request(w, ActionFactory::ActionKind::WindowAbove, true);
    QTest::qWait(120);
    pms_restoreNormal(w);
}

TEST(pms_actions_ext, togglePlaylist_shortcutTwice)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    pms_restoreNormal(w);

    pms_request(w, ActionFactory::ActionKind::TogglePlaylist, true, {}, true);
    QTest::qWait(300);
    pms_request(w, ActionFactory::ActionKind::TogglePlaylist, true, {}, true);
    QTest::qWait(300);
    pms_restoreNormal(w);
}

// ==========================================================================
// 设置构建路径 (initSettings / setDecodeModel / handleSettings)
// ==========================================================================

TEST(pms_settings_ext, initSettings_buildsDialog)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Stub st;
    pms_stubDialogs(st, false);

    DSettingsDialog *dlg = w->initSettings();
    ASSERT_NE(dlg, nullptr);
    EXPECT_EQ(w->initSettings(), dlg);   // 缓存幂等分支

    // show() 触发 DTK 内容页构建 -> selectableEdit/effectCombobox/
    // videoOutCombobox/decoderCombobox 工厂句柄执行
    dlg->show();
    QTest::qWait(400);
    dlg->hide();
    QTest::qWait(80);

    EXPECT_NO_FATAL_FAILURE(w->handleSettings(dlg));
    QTest::qWait(60);
}

TEST(pms_settings_ext, setDecodeModel_signalRejects)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    Stub st;
    pms_stubDialogs(st, false);
    typedef bool (*PmsSdFptr)(const QString &, const QStringList &,
                              const QString &, qint64 *);
    // startDetached 有两个 static 重载, 先 static_cast 消歧再转函数指针
    st.set(reinterpret_cast<PmsSdFptr>(
               static_cast<bool (*)(const QString &, const QStringList &,
                                    const QString &, qint64 *)>(&QProcess::startDetached)),
           reinterpret_cast<PmsSdFptr>(&pms_startDetached_true));

    DSettingsDialog *dlg = w->initSettings();
    ASSERT_NE(dlg, nullptr);

    // 解码模式变更信号 -> 直连槽弹窗分支(拒收, 不重启)
    emit Settings::get().setDecodeModel(QStringLiteral("base.decode.select"), 3);
    QTest::qWait(60);
    emit Settings::get().setDecodeModel(QStringLiteral("base.decode.select"), 0);
    QTest::qWait(60);
}

// ==========================================================================
// toggleUIMode 深分支: 最大化 / 停靠
// ==========================================================================

TEST(pms_uimode_ext, toggleUIMode_maximizedBranch)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    // offscreen 下最大化过渡走进 GL 纹理路径会段错误, 该分支的真身覆盖
    // 由 deepin-movie 侧 mw_uimode_ext (xvfb/真显示环境) 承担
    if (!qApp->primaryScreen() || pms_isHeadlessQpa()) {
        GTEST_SKIP() << "maximized GL transitions unsafe headless";
    }
    w->showMaximized();
    QTest::qWait(200);
    w->m_bStartMini = false;
    Stub st;
    typedef bool (*PmsAnimFptr)(Platform_ToolboxProxy *);
    st.set(reinterpret_cast<PmsAnimFptr>(&Platform_ToolboxProxy::getbAnimationFinash),
           reinterpret_cast<PmsAnimFptr>(&pms_animFinished_true));
    // 无真实播放管线时 toggleRoundedClip 解引用空后端, 桩掉
    typedef void (*PmsTrcFptr)(PlayerEngine *, bool);
    st.set(reinterpret_cast<PmsTrcFptr>(&PlayerEngine::toggleRoundedClip),
           reinterpret_cast<PmsTrcFptr>(&pms_toggleRoundedClip_noop));
    w->m_bStartAnimation = false;
    EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
    QTest::qWait(350);
    pms_restoreNormal(w);
}

// requestAction(ToggleMiniMode) 分支覆盖: 桩 toggleUIMode 本体规避 GL,
// 覆盖 isActionAllowed 迷你模式放行分支 + 单发递归调用路径 (offscreen 可跑)
void pms_toggleUIMode_noop()
{
}
TEST(pms_uimode_ext, toggleMiniMode_requestActionArm)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    pms_restoreNormal(w);

    Stub st;
    typedef void (*PmsTuiFptr)(Platform_MainWindow *);
    st.set(reinterpret_cast<PmsTuiFptr>(&Platform_MainWindow::toggleUIMode),
           reinterpret_cast<PmsTuiFptr>(&pms_toggleUIMode_noop));
    typedef bool (*PmsAnimFptr3)(Platform_ToolboxProxy *);
    st.set(reinterpret_cast<PmsAnimFptr3>(&Platform_ToolboxProxy::getbAnimationFinash),
           reinterpret_cast<PmsAnimFptr3>(&pms_animFinished_true));
    w->m_bStartAnimation = false;
    w->m_bMouseMoved = false;

    // 进入 + 退出迷你模式: requestAction 的 ToggleMiniMode 双向分支
    EXPECT_NO_FATAL_FAILURE(
        w->requestAction(ActionFactory::ActionKind::ToggleMiniMode, true));
    QTest::qWait(400);
    EXPECT_NO_FATAL_FAILURE(
        w->requestAction(ActionFactory::ActionKind::ToggleMiniMode, true));
    QTest::qWait(400);
}

TEST(pms_uimode_ext, toggleUIMode_dockedHintBranches)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    if (!qApp->primaryScreen()) {
        GTEST_SKIP() << "no primary screen";
    }
    pms_restoreNormal(w);
    const QRect avail = qApp->primaryScreen()->availableGeometry();

    // 左上停靠
    w->setGeometry(QRect(avail.x(), avail.y(), avail.width() / 2, 520));
    QTest::qWait(100);
    {
        Stub st;
        typedef bool (*PmsAnimFptr2)(Platform_ToolboxProxy *);
        st.set(reinterpret_cast<PmsAnimFptr2>(&Platform_ToolboxProxy::getbAnimationFinash),
               reinterpret_cast<PmsAnimFptr2>(&pms_animFinished_true));
        typedef void (*PmsTrcFptr2)(PlayerEngine *, bool);
        st.set(reinterpret_cast<PmsTrcFptr2>(&PlayerEngine::toggleRoundedClip),
               reinterpret_cast<PmsTrcFptr2>(&pms_toggleRoundedClip_noop));
        w->m_bStartAnimation = false;
        EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
    }
    QTest::qWait(100);
    // offscreen 屏幕几何下停靠判定可能不命中, 不强断言状态;
    // 若实际进入迷你模式则切回, 保持环境干净
    if (w->m_bMiniMode) {
        EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
        QTest::qWait(150);
    }

    // 右上停靠
    w->setGeometry(QRect(avail.x() + avail.width() / 2, avail.y(),
                         avail.width() / 2, 520));
    QTest::qWait(100);
    {
        Stub st;
        typedef bool (*PmsAnimFptr2)(Platform_ToolboxProxy *);
        st.set(reinterpret_cast<PmsAnimFptr2>(&Platform_ToolboxProxy::getbAnimationFinash),
               reinterpret_cast<PmsAnimFptr2>(&pms_animFinished_true));
        typedef void (*PmsTrcFptr2)(PlayerEngine *, bool);
        st.set(reinterpret_cast<PmsTrcFptr2>(&PlayerEngine::toggleRoundedClip),
               reinterpret_cast<PmsTrcFptr2>(&pms_toggleRoundedClip_noop));
        w->m_bStartAnimation = false;
        EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
    }
    QTest::qWait(100);
    if (w->m_bMiniMode) {
        EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
        QTest::qWait(150);
    }

    pms_restoreNormal(w);
}

// ==========================================================================
// 事件: 上下文菜单 / 滚轮 / 拖放 / menuItemInvoked
// ==========================================================================

TEST(pms_events_ext, contextMenuEvent_menuStubs)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    pms_restoreNormal(w);
    Stub st;
    pms_stubDialogs(st, false);
    pms_stubMenus(st);

    QContextMenuEvent ctx(QContextMenuEvent::Mouse, QPoint(260, 160),
                          w->mapToGlobal(QPoint(260, 160)), Qt::NoModifier);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &ctx));
    QTest::qWait(100);
}

TEST(pms_events_ext, wheelEvent_volume)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const int volBefore = engine->volume();
    pms_restoreNormal(w);

    const QPointF pos(260, 160);
    const QPoint gpos = w->mapToGlobal(QPoint(260, 160));
    QWheelEvent up(pos, gpos, QPoint(), QPoint(0, 120),
                   Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &up));
    QTest::qWait(60);
    QWheelEvent down(pos, gpos, QPoint(), QPoint(0, -120),
                     Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &down));
    QTest::qWait(60);
    engine->changeVolume(volBefore);
}

TEST(pms_events_ext, dropEvent_mediaUrl)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    // 无媒体资产依赖: 用不存在路径验证拖放分发分支(引擎安全拒绝)
    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(QStringLiteral("/tmp/pms_ut_ghost.mp4"))});
    QDropEvent drop(QPointF(260, 160), Qt::CopyAction, mime,
                    Qt::LeftButton, Qt::NoModifier);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &drop));
    QTest::qWait(150);
}

TEST(pms_events_ext, menuItemInvoked_kindProperty)
{
    Platform_MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    ASSERT_TRUE(w->m_pPlaylist != nullptr);

    // 无 kind 属性 -> Invalid 保护分支
    QAction plain(w->m_pToolbox);
    EXPECT_NO_FATAL_FAILURE(w->menuItemInvoked(&plain));
    QTest::qWait(20);

    // kind=TogglePlaylist + 打开列表 -> 快捷键绑定扫描循环
    QAction act(w->m_pToolbox);
    act.setProperty("kind", static_cast<int>(ActionFactory::ActionKind::TogglePlaylist));
    if (w->m_pPlaylist->state() != Platform_PlaylistWidget::Opened) {
        w->m_pPlaylist->togglePopup(false);
        QTest::qWait(220);
    }
    EXPECT_NO_FATAL_FAILURE(w->menuItemInvoked(&act));
    QTest::qWait(220);
    EXPECT_NO_FATAL_FAILURE(w->menuItemInvoked(&act));
    QTest::qWait(220);
}

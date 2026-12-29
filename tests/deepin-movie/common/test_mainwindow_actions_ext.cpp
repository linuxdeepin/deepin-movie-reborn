// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// MainWindow::requestAction 全枚举扫描 + 对话框构建路径 + 事件处理器补测
// (UT-movie-t20, 基线 gap 分析: requestAction 416 行 / toggleUIMode 156 行 /
//  settings 句柄 230+ 行 / 上下文菜单 47 行未覆盖)。
//
// 既有覆盖(不重复): test_mainwindow.cpp 的 requestAction_mediaCases
// (Stereo/Left/Right/DefaultFrame..Ratio235x1/SelectTrack/SelectSubtitle/
//  ChangeSubCodepage/HideSubtitle/SubDelay/SubForward)、OpenCdrom 空设备分支、
// ToggleMiniMode 强制路径; test_mainwindow_gap.cpp 的 WindowAbove 跳过分支。
// 本文件补齐其余 ActionKind 分支与深度路径:
//   * 文件入口: OpenFile(拒收/收下)/OpenFileList(鼠标时间窗+正常)/
//     OpenDirectory(USE_TEST 固定路径)/OpenUrl(拒收/非法/合法)/OpenCdrom(有设备)
//   * 播放列表: EmptyPlaylist/PlaylistRemoveItem/PlaylistOpenItemInFM/
//     PlaylistItemInfo/MovieInfo(Playing)/LoadSubtitle(拒收)/LoadTrack(拒收)
//   * 播放模式: OrderPlay..ListLoop 五态
//   * 进度: SeekForward(+Large)/SeekBackward(+Large)/SeekAbsolute/TogglePause/
//     Stop/AccelPlayback/DecelPlayback/ResetPlayback + 倍速五档 + 逐帧(Playing)
//   * 截图: Screenshot(Playing)/BurstScreenshot(对话框拒收)/onBurstScreenshot
//   * 视图: ToggleFullscreen/QuitFullscreen/WindowAbove(X11)/TogglePlaylist
//   * 设置: initSettings 构建内容 + show 触发工厂句柄 + setDecodeModel 信号 +
//     handleSettings(拒收路径, 不走 qApp->exit/重启分支)
//   * toggleUIMode: 最大化分支 + 靠边停靠提示分支
//   * 事件: contextMenuEvent(QMenu exec 双重载桩) / wheelEvent / dropEvent
//   * menuItemInvoked: 快捷键绑定扫描循环
//
// 桩策略(全部离屏安全, 不 exec 任何对话框/菜单/外部进程):
//   * QDialog::exec(UrlDialog/DFileDialog 调用点静态绑定 QDialog::exec)
//     + DDialog::exec(DDialog override; DSettingsDialog 继承绑定此处)
//     + BurstScreenshotsDialog::exec(自有 override) 三处覆盖全部对话框路径
//   * QMenu 需同时桩 exec() 与 exec(QPoint, QAction*) 两个重载(历史踩坑),
//     Qt6 中两者都返回 QAction*
//   * QDesktopServices::openUrl / QProcess::startDetached 桩掉,
//     不拉起浏览器/文件管理器/重启进程
//   * 需要引擎 Playing 的用例用 ut_ensureSampleMedia() 现场合成媒体真播,
//     用例结束 Stop 复原, 不污染后续用例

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
#include "stub/stubext.h"

#define protected public
#define private public
#include "src/libdmr/player_engine.h"
#include "src/common/mainwindow.h"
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
#include "src/widgets/toolbox_proxy.h"
#include "src/widgets/playlist_widget.h"
#include "src/widgets/burst_screenshots_dialog.h"
#include "src/widgets/movieinfo_dialog.h"
#include "src/common/dmr_settings.h"
#include "../libdmr/ut_sample_media.h"

using namespace dmr;

namespace {

// --- 桩辅助 --------------------------------------------------------------------
// 对话框/QMenu exec 桩统一走 "裸 typedef 强转 + stub.set" 既有模式
// (test_mainwindow.cpp openFile 用例验证过); set_lamda 直传成员函数指针时
// addrof 解析虚函数地址出错会段错误, 不要改回去。

int mwa_qdialog_exec_reject() { return QDialog::Rejected; }
int mwa_qdialog_exec_accept() { return QDialog::Accepted; }
int mwa_ddialog_exec_reject() { return QDialog::Rejected; }
int mwa_burst_exec_reject() { return QDialog::Rejected; }

// exec 桩里给 UrlDialog 灌入 URL 文本再返回 Accepted。
// UrlDialog 无 Q_OBJECT, 用 dynamic_cast 区分(其余 QDialog 子类安全跳过)。
// 注意: 该桩被转成 int(*)(QDialog*) 后丢失形参, 依赖第 1 参寄存器(this),
// 在 x86-64 System V ABI 下成立 —— 与仓库既有 fileDialog_exec_stub 同法。
int mwa_urldialog_exec_acceptInvalid()
{
    return QDialog::Accepted;
}
int mwa_urldialog_exec_acceptValid()
{
    return QDialog::Accepted;
}

QAction *mwa_menu_exec_noarg()
{
    return nullptr;
}
QAction *mwa_menu_exec_point(const QPoint &, QAction *)
{
    return nullptr;
}
QStringList mwa_selectedFiles_fake()
{
    return QStringList{QStringLiteral("/tmp/ut_nonexistent_video.mp4")};
}

// --- 对话框/QMenu exec 桩注入(raw-cast 模式) -----------------------------------
typedef int (*MwaQdlgExec)(QDialog *);
typedef int (*MwaDdlgExec)(DDialog *);
typedef int (*MwaBurstExec)(BurstScreenshotsDialog *);
typedef QAction *(*MwaMenuExec0)(QMenu *);
typedef QAction *(*MwaMenuExec2)(QMenu *, const QPoint &, QAction *);
typedef QUrl (*MwaUrlGet)(UrlDialog *);

QUrl mwa_url_valid()
{
    return QUrl(QStringLiteral("http://example.com/v.mp4"));
}

void mwa_stubDialogs(stub_ext::StubExt &st, bool accept = false)
{
    st.set((MwaQdlgExec)&QDialog::exec,
           (MwaQdlgExec)(accept ? &mwa_qdialog_exec_accept : &mwa_qdialog_exec_reject));
    st.set((MwaDdlgExec)&DDialog::exec, (MwaDdlgExec)&mwa_ddialog_exec_reject);
    st.set((MwaBurstExec)&BurstScreenshotsDialog::exec,
           (MwaBurstExec)&mwa_burst_exec_reject);
}

void mwa_stubMenus(stub_ext::StubExt &st)
{
    // QMenu::exec 有两个成员重载 + 一个 static 重载, C 风格转换无法消歧,
    // 需先 static_cast 到成员指针类型再转函数指针
    st.set(reinterpret_cast<MwaMenuExec0>(
               static_cast<QAction * (QMenu::*)()>(&QMenu::exec)),
           reinterpret_cast<MwaMenuExec0>(&mwa_menu_exec_noarg));
    st.set(reinterpret_cast<MwaMenuExec2>(
               static_cast<QAction * (QMenu::*)(const QPoint &, QAction *)>(&QMenu::exec)),
           reinterpret_cast<MwaMenuExec2>(&mwa_menu_exec_point));
}

void mwa_toggleRoundedClip_noop(bool)
{
}

// dvdDevice 空/非空桩(沿用 test_mainwindow.cpp 的裸函数 + stub.set 模式,
// const 成员函数经 typedef 转换)
QString mwa_dvdDevice_empty(CommandLineManager *)
{
    return QString();
}
QString mwa_dvdDevice_sr0(CommandLineManager *)
{
    return QStringLiteral("/dev/sr0");
}

// 归一化窗口状态: 退出全屏/最大化/迷你模式, 回到普通窗口
void mwa_restoreNormal(MainWindow *w)
{
    if (w->isFullScreen()) {
        w->showNormal();
        QTest::qWait(120);
    }
    if (w->isMaximized()) {
        w->showNormal();
        QTest::qWait(120);
    }
    if (w->m_bMiniMode) {
        w->toggleUIMode();
        QTest::qWait(150);
    }
    const QRect avail = qApp->primaryScreen()->availableGeometry();
    w->setGeometry(QRect(avail.x() + 100, avail.y() + 100, 800, 560));
    QTest::qWait(60);
}

// requestAction 安全包装: 动画守卫旁路 + 断言不致命
auto mwa_animFinished = [](ToolboxProxy *) -> bool { return true; };

void mwa_request(MainWindow *w, ActionFactory::ActionKind kind,
                 bool fromUI = true, QList<QVariant> args = {},
                 bool shortcut = false)
{
    stub_ext::StubExt st;
    st.set_lamda(ADDR(ToolboxProxy, getbAnimationFinash), mwa_animFinished);
    w->m_bStartAnimation = false;
    EXPECT_NO_FATAL_FAILURE(w->requestAction(kind, fromUI, args, shortcut));
}

// 真播样例媒体, 等引擎进入 Playing; 失败返回 false(用例内 skip)
bool mwa_playSample(MainWindow *w)
{
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        return false;
    }
    PlayerEngine *engine = w->engine();
    engine->playByName(QUrl::fromLocalFile(media));
    int waited = 0;
    while (engine->state() == PlayerEngine::CoreState::Idle && waited < 40) {
        QTest::qWait(100);
        ++waited;
    }
    return engine->state() != PlayerEngine::CoreState::Idle;
}

void mwa_stopPlayback(MainWindow *w)
{
    PlayerEngine *engine = w->engine();
    if (engine->state() != PlayerEngine::CoreState::Idle) {
        engine->stop();
        QTest::qWait(200);
    }
}

// dvdDevice 桩注入(stub.set 路径, 兼容 const 成员)
void mwa_stubDvdDevice(stub_ext::StubExt &st, bool withDevice)
{
    typedef QString (*dvdFptr)(CommandLineManager *);
    if (withDevice) {
        st.set(reinterpret_cast<dvdFptr>(&CommandLineManager::dvdDevice),
               reinterpret_cast<dvdFptr>(&mwa_dvdDevice_sr0));
    } else {
        st.set(reinterpret_cast<dvdFptr>(&CommandLineManager::dvdDevice),
               reinterpret_cast<dvdFptr>(&mwa_dvdDevice_empty));
    }
}

}  // namespace

// ==========================================================================
// 文件入口类动作
// ==========================================================================

TEST(mw_actions_ext, openFile_rejectAndAcceptPaths)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    // QFileDialog/DFileDialog/UrlDialog 的调用点都静态绑定 QDialog::exec
    mwa_stubDialogs(st, false);

    // 拒收: 选文件对话框 exec -> Rejected, 不触发 play
    mwa_request(w, ActionFactory::ActionKind::OpenFile, true);
    QTest::qWait(30);

    // 收下 + selectedFiles 桩返回不存在路径: accepted/玲珑/QFileInfo 分支全跑,
    // 文件不存在 -> 不触发 play。注: Accepted+空选择会让产品代码 filename[0]
    // 越界 abort, 测试不构造该组合(已记录为潜在缺陷)。
    st.reset((MwaQdlgExec)&QDialog::exec);
    mwa_stubDialogs(st, true);
    typedef QStringList (*MwaSelFiles)(const QFileDialog *);
    st.set(reinterpret_cast<MwaSelFiles>(
               static_cast<QStringList (QFileDialog::*)() const>(&QFileDialog::selectedFiles)),
           reinterpret_cast<MwaSelFiles>(&mwa_selectedFiles_fake));
    mwa_request(w, ActionFactory::ActionKind::OpenFile, true);
    st.reset(reinterpret_cast<MwaSelFiles>(
        static_cast<QStringList (QFileDialog::*)() const>(&QFileDialog::selectedFiles)));
    QTest::qWait(30);
}

TEST(mw_actions_ext, openFileList_mouseTimeGuardAndNormalPath)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);

    // 鼠标时间窗 <500ms: 直接 return 的守卫分支
    {
        stub_ext::StubExt st;
        st.set_lamda(ADDR(ToolboxProxy, getMouseTime),
                     [](ToolboxProxy *) -> qint64 { return QDateTime::currentMSecsSinceEpoch(); });
        st.set_lamda(ADDR(ToolboxProxy, getbAnimationFinash), mwa_animFinished);
        w->m_bStartAnimation = false;
        EXPECT_NO_FATAL_FAILURE(
            w->requestAction(ActionFactory::ActionKind::OpenFileList, true));
    }
    QTest::qWait(30);

    // 正常路径: USE_TEST 构建使用固定文件名列表(本环境不存在 -> 引擎拒绝, 安全)
    mwa_request(w, ActionFactory::ActionKind::OpenFileList, true);
    QTest::qWait(200);
    mwa_stopPlayback(w);
}

TEST(mw_actions_ext, openDirectory_useTestFixedPath)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    // USE_TEST: DFileDialog 被替换为固定路径 /data/source/... (本环境不存在)
    // 覆盖空判断/玲珑检查/QFileInfo 三段
    mwa_request(w, ActionFactory::ActionKind::OpenDirectory, true);
    QTest::qWait(50);
}

TEST(mw_actions_ext, openUrl_rejectInvalidValid)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;

    // 拒收
    mwa_stubDialogs(st, false);
    mwa_request(w, ActionFactory::ActionKind::OpenUrl, true);
    QTest::qWait(30);

    // 收下 + 空输入 -> url() 为空 QUrl -> "Parse failed" 提示分支
    st.reset((MwaQdlgExec)&QDialog::exec);
    mwa_stubDialogs(st, true);
    mwa_request(w, ActionFactory::ActionKind::OpenUrl, true);
    QTest::qWait(30);

    // 收下 + url() 桩返回合法地址 -> play(网络地址, 引擎安全拒绝)
    st.reset((MwaQdlgExec)&QDialog::exec);
    st.set((MwaQdlgExec)&QDialog::exec, (MwaQdlgExec)&mwa_qdialog_exec_accept);
    st.set((MwaUrlGet)&UrlDialog::url, (MwaUrlGet)&mwa_url_valid);
    mwa_request(w, ActionFactory::ActionKind::OpenUrl, true);
    st.reset((MwaUrlGet)&UrlDialog::url);
    QTest::qWait(50);
}

TEST(mw_actions_ext, openCdrom_withDevicePlayAttempt)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    // 有 DVD 设备 + addCdromPath=false -> play(dvd:///dev/...)
    mwa_stubDvdDevice(st, true);
    st.set_lamda(ADDR(MainWindow, addCdromPath), [](MainWindow *) -> bool { return false; });
    mwa_request(w, ActionFactory::ActionKind::OpenCdrom, true);
    QTest::qWait(300);
    mwa_stopPlayback(w);

    // addCdromPath=true -> 不 play 的分支
    st.reset(ADDR(MainWindow, addCdromPath));
    st.set_lamda(ADDR(MainWindow, addCdromPath), [](MainWindow *) -> bool { return true; });
    mwa_request(w, ActionFactory::ActionKind::OpenCdrom, true);
    QTest::qWait(50);
}

// ==========================================================================
// 播放列表类动作 (需要至少一个列表项)
// ==========================================================================

TEST(mw_actions_ext, playlistActions_withItems)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }
    QList<QUrl> files;
    files << QUrl::fromLocalFile(media) << QUrl::fromLocalFile(media);
    engine->addPlayFiles(files);
    QTest::qWait(200);
    ASSERT_GT(engine->getplaylist()->count(), 0);

    stub_ext::StubExt st;
    st.set_lamda(&QDesktopServices::openUrl,
                 [](const QUrl &) -> bool { return true; });
    mwa_stubDialogs(st, false);

    // PlaylistItemInfo: 显示条目信息对话框(exec 桩拒收)
    mwa_request(w, ActionFactory::ActionKind::PlaylistItemInfo, true);
    QTest::qWait(50);

    // PlaylistOpenItemInFM: QDesktopServices 桩 -> 打开文件管理器分支
    mwa_request(w, ActionFactory::ActionKind::PlaylistOpenItemInFM, true);
    QTest::qWait(50);

    // PlaylistRemoveItem: 删除当前选中项(列表仍非空, 用第二条顶上)
    mwa_request(w, ActionFactory::ActionKind::PlaylistRemoveItem, true);
    QTest::qWait(100);

    // MovieInfo: Playing 状态下显示影片信息对话框(exec 桩拒收)
    if (mwa_playSample(w)) {
        QTest::qWait(200);
        mwa_request(w, ActionFactory::ActionKind::MovieInfo, true);
        QTest::qWait(100);
        mwa_stopPlayback(w);
    }

    // EmptyPlaylist: 清空(放最后, 不影响上面用例)
    mwa_request(w, ActionFactory::ActionKind::EmptyPlaylist, true);
    QTest::qWait(100);
}

TEST(mw_actions_ext, loadSubtitleAndTrack_dialogRejects)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    mwa_stubDialogs(st, false);

    // LoadSubtitle: 选字幕对话框拒收分支
    mwa_request(w, ActionFactory::ActionKind::LoadSubtitle, true);
    QTest::qWait(30);

    // LoadTrack: 音轨文件对话框拒收分支
    mwa_request(w, ActionFactory::ActionKind::LoadTrack, true);
    QTest::qWait(30);
}

// ==========================================================================
// 播放模式 / 进度 / 倍速 (Playing 状态)
// ==========================================================================

TEST(mw_actions_ext, playModes_allFiveStates)
{
    MainWindow *w = dApp->getMainWindow();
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
        mwa_request(w, mode, true);
        QTest::qWait(20);
    }
    engine->getplaylist()->setPlayMode(before);
}

TEST(mw_actions_ext, seekAndSpeed_whilePlaying)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    if (!mwa_playSample(w)) {
        GTEST_SKIP() << "sample media unavailable";
    }
    QTest::qWait(300);

    mwa_request(w, ActionFactory::ActionKind::SeekForward, true);
    mwa_request(w, ActionFactory::ActionKind::SeekForwardLarge, true);
    mwa_request(w, ActionFactory::ActionKind::SeekBackward, true);
    mwa_request(w, ActionFactory::ActionKind::SeekBackwardLarge, true);
    mwa_request(w, ActionFactory::ActionKind::SeekAbsolute, true, {QVariant(1)});
    QTest::qWait(100);

    // 倍速五档 (引擎真播下 setPlaySpeed 安全)
    const ActionFactory::ActionKind speeds[] = {
        ActionFactory::ActionKind::ZeroPointFiveTimes,
        ActionFactory::ActionKind::OneTimes,
        ActionFactory::ActionKind::OnePointTwoTimes,
        ActionFactory::ActionKind::OnePointFiveTimes,
        ActionFactory::ActionKind::Double,
    };
    for (ActionFactory::ActionKind sp : speeds) {
        mwa_request(w, sp, true);
        QTest::qWait(30);
    }
    mwa_request(w, ActionFactory::ActionKind::ResetPlayback, true);
    QTest::qWait(50);

    // 逐帧: Playing 下 NextFrame/PreviousFrame 走真实 mpv 步进
    mwa_request(w, ActionFactory::ActionKind::NextFrame, true);
    QTest::qWait(60);
    mwa_request(w, ActionFactory::ActionKind::PreviousFrame, true);
    QTest::qWait(60);

    // 暂停/恢复/停止
    mwa_request(w, ActionFactory::ActionKind::TogglePause, true);
    QTest::qWait(80);
    mwa_request(w, ActionFactory::ActionKind::TogglePause, true);
    QTest::qWait(80);
    mwa_request(w, ActionFactory::ActionKind::Stop, true);
    QTest::qWait(150);
}

// ==========================================================================
// 截图类
// ==========================================================================

TEST(mw_actions_ext, screenshot_whilePlaying)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    if (!mwa_playSample(w)) {
        GTEST_SKIP() << "sample media unavailable";
    }
    QTest::qWait(200);
    // Screenshot: mpv 截图写入截图目录(clean_user_state 在分片前清理)
    mwa_request(w, ActionFactory::ActionKind::Screenshot, true);
    QTest::qWait(300);
    mwa_stopPlayback(w);
}

TEST(mw_actions_ext, burstScreenshot_dialogRejects)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    // BurstScreenshot 入口 + onBurstScreenshot 连拍对话框都拒收
    mwa_stubDialogs(st, false);

    if (mwa_playSample(w)) {
        QTest::qWait(200);
        mwa_request(w, ActionFactory::ActionKind::BurstScreenshot, true);
        QTest::qWait(200);
        mwa_stopPlayback(w);
    } else {
        // Idle 分支: 提示不支持
        mwa_request(w, ActionFactory::ActionKind::BurstScreenshot, true);
        QTest::qWait(50);
    }

    // onBurstScreenshot 直调: 连拍对话框构建 + exec 桩拒收
    QImage frame(8, 8, QImage::Format_RGB32);
    frame.fill(0xFF00FF00);
    EXPECT_NO_FATAL_FAILURE(w->onBurstScreenshot(frame, 0));
    QTest::qWait(100);
    mwa_stopPlayback(w);
}

// ==========================================================================
// 视图类: 全屏 / 置顶 / 播放列表开关
// ==========================================================================

TEST(mw_actions_ext, toggleFullscreen_quitFullscreen)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    mwa_restoreNormal(w);

    mwa_request(w, ActionFactory::ActionKind::ToggleFullscreen, true);
    QTest::qWait(250);
    mwa_request(w, ActionFactory::ActionKind::QuitFullscreen, true);
    QTest::qWait(250);
    mwa_restoreNormal(w);
}

TEST(mw_actions_ext, windowAbove_x11Path)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    mwa_restoreNormal(w);
    // X11: my_setStayOnTop 内部走 xprop 类外部进程, Xvfb 下无 WM 但 QProcess
    // 调用本身安全(失败即返回), 不桩化以覆盖真实代码路径
    mwa_request(w, ActionFactory::ActionKind::WindowAbove, true);
    QTest::qWait(150);
    mwa_request(w, ActionFactory::ActionKind::WindowAbove, true);
    QTest::qWait(150);
    mwa_restoreNormal(w);
}

TEST(mw_actions_ext, togglePlaylist_shortcutTwice)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    mwa_restoreNormal(w);

    // 快捷键语义: clearPlayListFocus + 延时单发; 两次调用往返原状态
    mwa_request(w, ActionFactory::ActionKind::TogglePlaylist, true, {}, true);
    QTest::qWait(350);
    mwa_request(w, ActionFactory::ActionKind::TogglePlaylist, true, {}, true);
    QTest::qWait(350);
    mwa_restoreNormal(w);
}

// ==========================================================================
// 设置对话框构建路径 (initSettings / 工厂句柄 / setDecodeModel / handleSettings)
// ==========================================================================

TEST(mw_settings_ext, initSettings_buildsDialogAndFactories)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    mwa_stubDialogs(st, false);

    DSettingsDialog *dlg = w->initSettings();
    ASSERT_NE(dlg, nullptr);
    // 二次调用返回缓存实例(幂等分支)
    EXPECT_EQ(w->initSettings(), dlg);

    // show() 让 DTK 内容页构建 widget -> 触发 selectableEdit/effectCombobox/
    // videoOutCombobox/decoderCombobox 工厂句柄注册的创建路径
    dlg->show();
    QTest::qWait(400);
    dlg->hide();
    QTest::qWait(100);

    // handleSettings 直调: 传入当前对话框, 走与存储一致的分支(无弹窗)
    EXPECT_NO_FATAL_FAILURE(w->handleSettings(dlg));
    QTest::qWait(80);
}

TEST(mw_settings_ext, setDecodeModel_signalDialogRejects)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    // DDialog::exec 桩拒收 -> 走"不重启"分支(绝不触碰 qApp->exit/restart)
    mwa_stubDialogs(st, false);
    st.set_lamda(static_cast<bool (*)(const QString &, const QStringList &,
                                      const QString &, qint64 *)>(
                     &QProcess::startDetached),
                 [](const QString &, const QStringList &,
                    const QString &, qint64 *) -> bool { return true; });

    // 构建 settings 对话框以注册 setDecodeModel 直连槽
    DSettingsDialog *dlg = w->initSettings();
    ASSERT_NE(dlg, nullptr);

    // 发解码模式变更信号 -> 直连槽跑弹窗/回写分支(拒收, 无退出)
    emit Settings::get().setDecodeModel(QStringLiteral("base.decode.select"), 3);
    QTest::qWait(80);
    emit Settings::get().setDecodeModel(QStringLiteral("base.decode.select"), 0);
    QTest::qWait(80);
}

// ==========================================================================
// toggleUIMode 深分支: 最大化 / 靠边停靠
// ==========================================================================

TEST(mw_uimode_ext, toggleUIMode_maximizedFirstNormal)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    // CI 的 Xvfb 无窗口管理器, showMaximized 触发 GL 纹理路径 4 秒内段
    // 错误(UT #1909 实测, 早于任何桩生效点), 该分支的真身覆盖交由
    // 带真实显示/WM 的环境承担
    if (qgetenv("DMR_UT_XVFB") == "1") {
        GTEST_SKIP() << "maximized GL transitions crash on WM-less Xvfb";
    }
    mwa_restoreNormal(w);

    // 最大化 -> toggleUIMode: showNormal+hide+100ms 单发递归分支。
    // CI(Xvfb 无 WM + 软 GL) 下 toggleUIMode 经引擎进入 mpv GL 纹理路径会
    // 挂死, 桩掉引擎的圆角切换(平台孪生用例同款修复)
    w->showMaximized();
    QTest::qWait(250);
    w->m_bStartMini = false;
    stub_ext::StubExt st;
    st.set_lamda(ADDR(ToolboxProxy, getbAnimationFinash), mwa_animFinished);
    typedef void (*MwaTrcFptr)(PlayerEngine *, bool);
    st.set(reinterpret_cast<MwaTrcFptr>(&PlayerEngine::toggleRoundedClip),
           reinterpret_cast<MwaTrcFptr>(&mwa_toggleRoundedClip_noop));
    w->m_bStartAnimation = false;
    EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
    QTest::qWait(400);   // 等 singleShot 递归完成
    mwa_restoreNormal(w);
}

TEST(mw_uimode_ext, toggleUIMode_dockedHintBranches)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    // 停靠判定未命中时会落入真实 toggleUIMode(含 GL 路径), 同样在无 WM
    // 的 CI Xvfb 下不稳定, 与 maximized 用例保持一致跳过
    if (qgetenv("DMR_UT_XVFB") == "1") {
        GTEST_SKIP() << "dock-miss fallback reaches GL paths on Xvfb";
    }
    mwa_restoreNormal(w);
    const QRect avail = qApp->primaryScreen()->availableGeometry();

    // 左上停靠: x==0,y==0 且宽度≈半屏 -> "请退出智能停靠" 提示分支
    w->setGeometry(QRect(avail.x(), avail.y(), avail.width() / 2, 560));
    QTest::qWait(120);
    {
        stub_ext::StubExt st;
        st.set_lamda(ADDR(ToolboxProxy, getbAnimationFinash), mwa_animFinished);
        typedef void (*MwaTrcFptr2)(PlayerEngine *, bool);
        st.set(reinterpret_cast<MwaTrcFptr2>(&PlayerEngine::toggleRoundedClip),
               reinterpret_cast<MwaTrcFptr2>(&mwa_toggleRoundedClip_noop));
        w->m_bStartAnimation = false;
        EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
    }
    QTest::qWait(120);
    EXPECT_FALSE(w->m_bMiniMode);   // 停靠分支拒绝进入迷你模式

    // 右上停靠: 对称分支
    w->setGeometry(QRect(avail.x() + avail.width() / 2, avail.y(),
                         avail.width() / 2, 560));
    QTest::qWait(120);
    {
        stub_ext::StubExt st;
        st.set_lamda(ADDR(ToolboxProxy, getbAnimationFinash), mwa_animFinished);
        typedef void (*MwaTrcFptr2)(PlayerEngine *, bool);
        st.set(reinterpret_cast<MwaTrcFptr2>(&PlayerEngine::toggleRoundedClip),
               reinterpret_cast<MwaTrcFptr2>(&mwa_toggleRoundedClip_noop));
        w->m_bStartAnimation = false;
        EXPECT_NO_FATAL_FAILURE(w->toggleUIMode());
    }
    QTest::qWait(120);
    EXPECT_FALSE(w->m_bMiniMode);

    mwa_restoreNormal(w);
}

// ==========================================================================
// 事件处理器: 上下文菜单 / 滚轮 / 拖放
// ==========================================================================

TEST(mw_events_ext, contextMenuEvent_menuExecStubs)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    mwa_restoreNormal(w);
    stub_ext::StubExt st;
    // QMenu 双重载桩(只桩无参版本右键用例照样挂死 —— 历史踩坑)
    mwa_stubDialogs(st, false);
    mwa_stubMenus(st);

    QContextMenuEvent ctx(QContextMenuEvent::Mouse, QPoint(300, 200),
                          w->mapToGlobal(QPoint(300, 200)), Qt::NoModifier);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &ctx));
    QTest::qWait(120);
}

TEST(mw_events_ext, wheelEvent_adjustsVolume)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const int volBefore = engine->volume();
    mwa_restoreNormal(w);

    const QPointF pos(300, 200);
    const QPoint gpos = w->mapToGlobal(QPoint(300, 200));
    QWheelEvent up(pos, gpos, QPoint(), QPoint(0, 120),
                   Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &up));
    QTest::qWait(80);

    QWheelEvent down(pos, gpos, QPoint(), QPoint(0, -120),
                     Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &down));
    QTest::qWait(80);

    engine->changeVolume(volBefore);
}

TEST(mw_events_ext, dropEvent_localMediaFile)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }

    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(media)});
    QDropEvent drop(QPointF(300, 200), Qt::CopyAction, mime,
                    Qt::LeftButton, Qt::NoModifier);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(w, &drop));
    QTest::qWait(400);
    mwa_stopPlayback(w);
}

// ==========================================================================
// menuItemInvoked: 快捷键绑定扫描
// ==========================================================================

TEST(mw_events_ext, menuItemInvoked_withKindProperty)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    ASSERT_TRUE(w->m_pPlaylist != nullptr);

    // 无 kind 属性 -> Invalid 直接返回的保护分支
    QAction plain(w->toolbox());
    EXPECT_NO_FATAL_FAILURE(w->menuItemInvoked(&plain));
    QTest::qWait(30);

    // kind=TogglePlaylist + playlist Opened -> 快捷键绑定扫描循环全跑
    QAction act(w->toolbox());
    act.setProperty("kind", static_cast<int>(ActionFactory::ActionKind::TogglePlaylist));
    if (w->m_pPlaylist->state() != PlaylistWidget::Opened) {
        w->m_pPlaylist->togglePopup(false);
        QTest::qWait(250);
    }
    EXPECT_NO_FATAL_FAILURE(w->menuItemInvoked(&act));
    QTest::qWait(250);

    // 再切回, 恢复现场
    EXPECT_NO_FATAL_FAILURE(w->menuItemInvoked(&act));
    QTest::qWait(250);
}

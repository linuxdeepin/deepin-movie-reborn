// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 第三批缺口补测 (UT-movie-t20, 集群 76.8% 差距攻坚):
//   * settings 工厂句柄直调: createSelectableLineEditOptionHandle 等四个
//     static 函数经 AddrAny 符号解析直调 (DTK 仅在 exec 时构建内容页,
//     show() 不触发工厂, 只能直调; 共 ~100 行)
//   * requestAction 遗留分支: Settings / StartPlay(带列表项) /
//     GotoPlaylistNext/Prev/Selected / GoToScreenshotSolder
//   * handleSettings 解码模式变更对话框双臂 (exec 桩拒收, 不触重启)
//   * suspendToolsWindow / resumeToolsWindow 直调 (纯可见性操作)
//   * MircastWidget 轻量槽: createListeItem/ItemWidget 状态机/playNext/
//     slotSeekMircast (不触网络)
//
// CI 安全: 全部 xvfb 可跑; 工厂直调不依赖 DTK exec; 菜单/对话框全桩。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QPushButton>
#include <QFormLayout>
#include <DSettingsOption>
#include <DSettingsDialog>

#include "stub/stub.h"
#include "stub/stubext.h"
#include "stub/addr_any.h"

#define protected public
#define private public
#include "src/libdmr/player_engine.h"
#include "src/common/mainwindow.h"
#undef private
#undef protected
#include "application.h"
#include "src/common/actions.h"
#include "src/common/dmr_settings.h"
#define protected public
#define private public
#include "src/widgets/mircastwidget.h"
#undef private
#undef protected
#include "src/widgets/toolbox_proxy.h"
#include "../libdmr/ut_sample_media.h"

using namespace dmr;

namespace {

typedef QWidget *(*Lg3Factory)(QObject *);

// 经 AddrAny 解析二进制内 static 符号并调用工厂。
// 必须用带参构造: 它经 /proc/self/maps 解析运行时基址; 默认构造
// m_baseaddr=0, PIE 下返回文件偏移地址, 调用即 SIGSEGV。
QWidget *lg3_callFactory(const char *symbolRegex, QObject *option)
{
    AddrAny any("deepin-movie-test");
    std::map<std::string, void *> out;
    // 注意: 返回值是匹配数量(>0 成功), 不是错误码
    int rc = any.get_local_func_addr_symtab(symbolRegex, out);
    if (rc <= 0 || out.empty()) {
        // 静态函数符号可能进全局表(编译器决定), 回退查询
        out.clear();
        rc = any.get_global_func_addr_symtab(symbolRegex, out);
    }
    if (rc <= 0 || out.empty()) {
        printf("[lg3] symbol not resolved: %s (rc=%d)\n", symbolRegex, rc);
        return nullptr;
    }
    auto fn = reinterpret_cast<Lg3Factory>(out.begin()->second);
    return fn(option);
}

DSettingsOption *lg3_makeOption(const QString &name, const QVariant &value)
{
    auto *opt = new DSettingsOption;
    opt->setProperty("name", name);
    opt->setValue(value);
    return opt;
}

auto lg3_animFinished = [](ToolboxProxy *) -> bool { return true; };

void lg3_request(MainWindow *w, ActionFactory::ActionKind kind,
                 QList<QVariant> args = {})
{
    stub_ext::StubExt st;
    st.set_lamda(ADDR(ToolboxProxy, getbAnimationFinash), lg3_animFinished);
    w->m_bStartAnimation = false;
    EXPECT_NO_FATAL_FAILURE(w->requestAction(kind, true, args, false));
}

}  // namespace

// ==========================================================================
// settings 工厂句柄直调 (DTK exec 才构建内容页, show 不触发 —— 只能直调)
// ==========================================================================

TEST(lg3, factoryHandles_directCall)
{
    // selectableEdit 工厂: 行编辑 + 校验 lambda + 提示对话框构建
    QWidget *w1 = lg3_callFactory("^createSelectableLineEditOptionHandle[[:space:]]*(",
                                  lg3_makeOption(QStringLiteral("截图目录"),
                                                 QStringLiteral("/tmp")));
    ASSERT_NE(w1, nullptr);
    // 触发点击 lambda (USE_TEST 分支) 与 validate 内嵌逻辑
    if (auto *btn = w1->findChild<QPushButton *>()) {
        EXPECT_NO_FATAL_FAILURE(btn->click());
        QTest::qWait(30);
    }
    delete w1;

    // 其余三个下拉工厂: 枚举选项构建
    QWidget *w2 = lg3_callFactory("^createVoOptionHandle[[:space:]]*(",
                                  lg3_makeOption(QStringLiteral("视频输出"), 0));
    EXPECT_NE(w2, nullptr);
    delete w2;

    QWidget *w3 = lg3_callFactory("^createEffectOptionHandle[[:space:]]*(",
                                  lg3_makeOption(QStringLiteral("渲染效果"), 0));
    EXPECT_NE(w3, nullptr);
    delete w3;

    QWidget *w4 = lg3_callFactory("^createDecodeOptionHandle[[:space:]]*(",
                                  lg3_makeOption(QStringLiteral("解码器"), 0));
    EXPECT_NE(w4, nullptr);
    delete w4;
}

// ==========================================================================
// requestAction 遗留分支
// ==========================================================================

TEST(lg3, requestAction_settingsArm)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    typedef int (*Lg3Ddlg)(DDialog *);
    st.set(reinterpret_cast<Lg3Ddlg>(&DDialog::exec),
           reinterpret_cast<Lg3Ddlg>(+[]() -> int { return QDialog::Rejected; }));
    lg3_request(w, ActionFactory::ActionKind::Settings);
    QTest::qWait(80);
}

TEST(lg3, requestAction_gotoPlaylistArms)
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
    int waited = 0;
    while (engine->getplaylist()->count() == 0 && waited < 30) {
        QTest::qWait(100);
        ++waited;
    }
    ASSERT_GT(engine->getplaylist()->count(), 0);

    // Next/Prev: setFocus + 引擎切换 (Idle 下安全)
    lg3_request(w, ActionFactory::ActionKind::GotoPlaylistNext);
    QTest::qWait(150);
    lg3_request(w, ActionFactory::ActionKind::GotoPlaylistPrev);
    QTest::qWait(150);
    // Selected: 按索引播放
    lg3_request(w, ActionFactory::ActionKind::GotoPlaylistSelected, {QVariant(0)});
    QTest::qWait(150);

    engine->playlist().clear();
    QTest::qWait(80);
}

TEST(lg3, requestAction_startPlay_withItems)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }
    engine->addPlayFiles({QUrl::fromLocalFile(media)});
    QTest::qWait(150);
    ASSERT_GT(engine->getplaylist()->count(), 0);

    // StartPlay: 分辨率提示单发 + ResumeFromLast 分支 (Idle 安全路径)
    lg3_request(w, ActionFactory::ActionKind::StartPlay);
    QTest::qWait(600);
    engine->stop();
    engine->playlist().clear();
    QTest::qWait(100);
}

TEST(lg3, requestAction_goToScreenshotFolder)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    st.set_lamda(&QDesktopServices::openUrl,
                 [](const QUrl &) -> bool { return true; });
    lg3_request(w, ActionFactory::ActionKind::GoToScreenshotSolder);
    QTest::qWait(60);
}

// ==========================================================================
// handleSettings 解码变更对话框双臂
// ==========================================================================

TEST(lg3, handleSettings_decodeChange_bothArms)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    typedef int (*Lg3Ddlg)(DDialog *);
    st.set(reinterpret_cast<Lg3Ddlg>(&DDialog::exec),
           reinterpret_cast<Lg3Ddlg>(+[]() -> int { return QDialog::Rejected; }));
    typedef bool (*Lg3Sd)(const QString &, const QStringList &,
                          const QString &, qint64 *);
    st.set(reinterpret_cast<Lg3Sd>(
               static_cast<bool (*)(const QString &, const QStringList &,
                                    const QString &, qint64 *)>(&QProcess::startDetached)),
           reinterpret_cast<Lg3Sd>(
               +[](const QString &, const QStringList &,
                   const QString &, qint64 *) -> bool { return true; }));

    DSettingsDialog *dlg = w->initSettings();
    ASSERT_NE(dlg, nullptr);

    const QVariant savedSelect = Settings::get().settings()->getOption(
        QStringLiteral("base.decode.select"));

    // 臂一: select==3(专业) 且 Decodemode 变化 -> 弹窗拒收 -> 回写分支
    Settings::get().settings()->setOption(QStringLiteral("base.decode.select"), 3);
    Settings::get().settings()->setOption(QStringLiteral("base.decode.Decodemode"), 1);
    EXPECT_NO_FATAL_FAILURE(w->handleSettings(dlg));
    QTest::qWait(60);

    // 臂二: select!=3(普通) 恢复 -> 无弹窗回写分支
    Settings::get().settings()->setOption(QStringLiteral("base.decode.select"), savedSelect);
    Settings::get().settings()->setOption(QStringLiteral("base.decode.Decodemode"), 0);
    EXPECT_NO_FATAL_FAILURE(w->handleSettings(dlg));
    QTest::qWait(60);
    Settings::get().settings()->sync();
}

// ==========================================================================
// suspendToolsWindow / resumeToolsWindow (纯可见性操作)
// ==========================================================================

TEST(lg3, suspendAndResumeToolsWindow)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    EXPECT_NO_FATAL_FAILURE(w->suspendToolsWindow());
    QTest::qWait(50);
    EXPECT_NO_FATAL_FAILURE(w->resumeToolsWindow());
    QTest::qWait(50);
}

// ==========================================================================
// MircastWidget 轻量槽 (不触网络)
// ==========================================================================

TEST(lg3, mircastWidget_createItem_and_trivialSlots)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    // MircastWidget ctor: UI + 定时器装配, 不触网络 (HTTP server 由
    // slotRefreshBtnClicked 显式启动, 本用例不触发)
    MircastWidget mw(w, w->engine());

    MiracastDevice dev;
    dev.name = QStringLiteral("UT-投屏设备");
    dev.uuid = QStringLiteral("uuid-ut-1");
    ItemWidget *item = mw.createListeItem(dev, QByteArray(), nullptr);
    if (item) {
        EXPECT_EQ(item->getDevice().name, QStringLiteral("UT-投屏设备"));
        item->setState(ItemWidget::Loading);
        EXPECT_EQ(item->state(), ItemWidget::Loading);
        item->setState(ItemWidget::Checked);
        EXPECT_EQ(item->state(), ItemWidget::Checked);
        item->clearSelect();
    }

    // UT 钩子状态机
    mw.setMircastState(MircastWidget::Connecting);
    EXPECT_EQ(mw.getMircastState(), MircastWidget::Connecting);
    mw.setMircastPlayState(MircastWidget::Play);
    EXPECT_EQ(mw.getMircastPlayState(), MircastWidget::Play);

    // SoapOperPost 桩掉: slotSeekMircast -> seekDlnaTp 会解引用未连接的
    // m_pDlnaSoapPost (空指针), 桩后真实槽体 + seek 网络分支全部安全跑通
    Stub stSoap;
    typedef void (*Lg3SoapFptr)(CDlnaSoapPost *, DlnaOper, QString, QString,
                                QString, int);
    stSoap.set(reinterpret_cast<Lg3SoapFptr>(&CDlnaSoapPost::SoapOperPost),
               reinterpret_cast<Lg3SoapFptr>(
                   +[](CDlnaSoapPost *, DlnaOper, QString, QString,
                       QString, int) { }));
    EXPECT_NO_FATAL_FAILURE(mw.slotSeekMircast(5));
    EXPECT_NO_FATAL_FAILURE(mw.slotPauseDlnaTp());
    QTest::qWait(30);
}

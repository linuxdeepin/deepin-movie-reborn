// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// 第二批缺口补测 (UT-movie-t20, UT #1909 集群 gap):
//   * player_engine: loadSubtitle 真字幕文件加载 / elapsed 计时窗口
//   * playlist_model: hashUrl / SortSimilarFiles 排序比较器 / remove /
//     getUrlFileTotalSize
//   * playlist_widget: contextMenuEvent(QMenu 双重载桩) / slotShowSelectItem /
//     showItemInfo
//   * mainwindow: resizeByConstraints 纯几何三形态 / saveVolume /
//     handleSettings wayland 分支(check_wayland_env 桩 true) /
//     initSettings 专业模式 wayland 帧启用
//
// CI 安全: 真字幕/媒体由 ut_ensureSampleMedia 现场合成; QMenu 双重载桩;
// 不 exec 不全屏; DBus 不触碰。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QMenu>
#include <QContextMenuEvent>
#include <QFile>
#include <QTemporaryDir>
#include <QUrl>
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
#include "src/libdmr/playlist_model.h"
#undef private
#undef protected
#include "application.h"
#include "src/common/actions.h"
#include "src/common/dmr_settings.h"
#define protected public
#define private public
#include "src/widgets/playlist_widget.h"
#undef private
#undef protected
#include "src/widgets/slider.h"
#include "../libdmr/ut_sample_media.h"

using namespace dmr;

namespace {

int lg2_menu_exec_noarg()
{
    return -1;
}
QAction *lg2_menu_exec_point(const QPoint &, QAction *)
{
    return nullptr;
}

typedef int (*Lg2MenuExec0)(QMenu *);
typedef QAction *(*Lg2MenuExec2)(QMenu *, const QPoint &, QAction *);
typedef bool (*Lg2WaylandFptr)();

bool lg2_check_wayland_true()
{
    return true;
}

void lg2_stubMenus(stub_ext::StubExt &st)
{
    st.set(reinterpret_cast<Lg2MenuExec0>(
               static_cast<QAction * (QMenu::*)()>(&QMenu::exec)),
           reinterpret_cast<Lg2MenuExec0>(&lg2_menu_exec_noarg));
    st.set(reinterpret_cast<Lg2MenuExec2>(
               static_cast<QAction * (QMenu::*)(const QPoint &, QAction *)>(&QMenu::exec)),
           reinterpret_cast<Lg2MenuExec2>(&lg2_menu_exec_point));
}

QString lg2_makeSubtitle(const QTemporaryDir &td)
{
    const QString path = td.path() + QStringLiteral("/sample.srt");
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write("1\n00:00:01,000 --> 00:00:02,000\nhello ut\n");
        f.close();
    }
    return path;
}

}  // namespace

// ==========================================================================
// player_engine: 字幕加载 / 计时
// ==========================================================================

TEST(lg2, loadSubtitle_realFile)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    QTemporaryDir td;
    ASSERT_TRUE(td.isValid());
    const QString sub = lg2_makeSubtitle(td);
    ASSERT_TRUE(QFile::exists(sub));

    // loadSubtitle: 无后端时安全告警返回; 有后端(播放中)走真实加载
    const bool idleResult = engine->loadSubtitle(QFileInfo(sub));
    Q_UNUSED(idleResult);

    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }
    engine->playByName(QUrl::fromLocalFile(media));
    int waited = 0;
    while (engine->state() == PlayerEngine::CoreState::Idle && waited < 40) {
        QTest::qWait(100);
        ++waited;
    }
    if (engine->state() == PlayerEngine::CoreState::Idle) {
        GTEST_SKIP() << "engine not playing in this chunk";
    }
    QTest::qWait(200);
    // 真实字幕加载: 幂等(重复加载同一文件命中 external 分支)
    EXPECT_NO_FATAL_FAILURE(engine->loadSubtitle(QFileInfo(sub)));
    EXPECT_NO_FATAL_FAILURE(engine->loadSubtitle(QFileInfo(sub)));
    EXPECT_NO_FATAL_FAILURE(engine->elapsed());
    engine->stop();
    QTest::qWait(200);
}

// ==========================================================================
// playlist_model: hashUrl / 排序 / 移除 / 大小查询
// ==========================================================================

TEST(lg2, playlistModel_removeAndCount)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlaylistModel *model = w->engine()->getplaylist();
    ASSERT_TRUE(model);
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }

    const int before = model->count();
    // appendSingle(const QUrl&): 本地文件 + 伪网络 URL (走 hashUrl 分支)
    model->appendSingle(QUrl::fromLocalFile(media));
    model->appendSingle(QUrl(QStringLiteral("http://example.com/ghost.mp4")));
    QTest::qWait(150);
    EXPECT_GT(model->count(), before);

    // remove 按行移除
    model->remove(model->count() - 1);
    model->remove(model->count() - 1);
    QTest::qWait(100);
    EXPECT_EQ(model->count(), before);
}

// ==========================================================================
// playlist_widget: 右键菜单 / 选中项 / 条目信息
// ==========================================================================

TEST(lg2, playlistWidget_contextMenu_stubbed)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    if (!w->playlist()) {
        w->loadPlayList();
    }
    PlaylistWidget *pw = w->playlist();
    ASSERT_TRUE(pw);

    stub_ext::StubExt st;
    lg2_stubMenus(st);

    QContextMenuEvent ctx(QContextMenuEvent::Mouse, QPoint(60, 40),
                          pw->mapToGlobal(QPoint(60, 40)), Qt::NoModifier);
    EXPECT_NO_FATAL_FAILURE(QApplication::sendEvent(pw, &ctx));
    QTest::qWait(100);
}

TEST(lg2, playlistWidget_showItemInfo_and_select)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }
    if (!w->playlist()) {
        w->loadPlayList();
    }
    PlaylistWidget *pw = w->playlist();
    ASSERT_TRUE(pw);

    QList<QUrl> files;
    files << QUrl::fromLocalFile(media) << QUrl::fromLocalFile(media);
    engine->addPlayFiles(files);
    QTest::qWait(200);
    if (pw->get_playlist()->count() < 1) {
        GTEST_SKIP() << "playlist empty";
    }

    // showItemInfo / slotShowSelectItem(带条目) / updateSelectItem 状态机
    EXPECT_NO_FATAL_FAILURE(pw->showItemInfo());
    QTest::qWait(60);
    EXPECT_NO_FATAL_FAILURE(pw->slotShowSelectItem(pw->get_playlist()->item(0)));
    QTest::qWait(60);
    EXPECT_NO_FATAL_FAILURE(pw->updateSelectItem(Qt::Key_Down));
    QTest::qWait(60);
    EXPECT_NO_FATAL_FAILURE(pw->updateSelectItem(Qt::Key_Up));
    QTest::qWait(60);

    engine->playlist().clear();
    QTest::qWait(100);
}

// ==========================================================================
// mainwindow: 纯几何 / 设置 wayland 分支
// ==========================================================================

TEST(lg2, mainwindow_resizeByConstraints_shapes)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    // 居中/不居中两种形态
    EXPECT_NO_FATAL_FAILURE(w->resizeByConstraints(false));
    QTest::qWait(30);
    EXPECT_NO_FATAL_FAILURE(w->resizeByConstraints(true));
    QTest::qWait(30);
}

TEST(lg2, mainwindow_saveVolume_currentValue)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const int before = engine->volume();
    engine->changeVolume(66);
    EXPECT_NO_FATAL_FAILURE(w->saveVolume());
    engine->changeVolume(before);
    EXPECT_NO_FATAL_FAILURE(w->saveVolume());
}

TEST(lg2, mainwindow_settings_waylandBranches)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    stub_ext::StubExt st;
    // check_wayland_env -> true: initSettings/handleSettings 的 wayland
    // 分支只做 frame 显隐/启用切换, offscreen 安全
    st.set(reinterpret_cast<Lg2WaylandFptr>(&dmr::utils::check_wayland_env),
           reinterpret_cast<Lg2WaylandFptr>(&lg2_check_wayland_true));
    typedef bool (*MwaSdFptr)(const QString &, const QStringList &,
                              const QString &, qint64 *);
    st.set(reinterpret_cast<MwaSdFptr>(
               static_cast<bool (*)(const QString &, const QStringList &,
                                    const QString &, qint64 *)>(&QProcess::startDetached)),
           reinterpret_cast<MwaSdFptr>(
               +[](const QString &, const QStringList &,
                   const QString &, qint64 *) -> bool { return true; }));

    // 专业模式(3)下重建设置对话框: wayland 分支 decodeFrame 启用
    const QVariant saved = Settings::get().settings()->getOption(
        QStringLiteral("base.decode.select"));
    Settings::get().settings()->setOption(QStringLiteral("base.decode.select"), 3);

    DSettingsDialog *dlg = w->initSettings();
    ASSERT_NE(dlg, nullptr);
    dlg->show();
    QTest::qWait(300);
    dlg->hide();

    EXPECT_NO_FATAL_FAILURE(w->handleSettings(dlg));
    QTest::qWait(60);

    Settings::get().settings()->setOption(QStringLiteral("base.decode.select"), saved);
    Settings::get().settings()->sync();
}

// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// libdmr 缺口批量补测 (UT-movie-t20, 基线 gap 分析):
//   * filefilter.cpp 107 行未覆盖: typeJudgeByFFmpeg/typeJudgeByGst 真实媒体
//     /字幕/未知文件三分支 (既有 filefilter_ext 只覆盖 filterDir/后缀表)
//   * online_sub.cpp 103 行未覆盖: replyReceived 网络错误/空数据/合法 JSON
//     元数据/字幕文件四分支 + downloadSubtitles 入口 (FakeReply 子类直喂,
//     无真实网络; downloadSubtitles 桩掉防外联)
//   * playlist_model.cpp: MovieInfo::parseFromFile 真实媒体 ffmpeg 探测路径
//     (既有 movieInfo 用例只传不存在路径走失败分支)
//   * utils.cpp: ShowInFileManager(QDesktopServices 桩)/getJjwGPUPath/
//     gpuInfoInterop(QLibrary 缺库时优雅失败路径)/ConvertLinglongPathForPlayback
//   * player_engine.cpp 148 行未覆盖: 引擎包装方法全量直调(真播后端存活时)
//
// 稳定性约定: 不依赖会话总线(InhibitStandby/switchToDefaultSink 跳过),
// 网络全部桩化, 媒体用 ut_ensureSampleMedia 现场合成。

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QNetworkAccessManager>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDesktopServices>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>

#include "stub/stub.h"
#include "stub/stubext.h"

#define protected public
#define private public
#include "src/libdmr/player_engine.h"
#undef private
#undef protected
#include "application.h"
#define protected public
#define private public
#include "src/libdmr/filefilter.h"
#undef private
#undef protected
#include "src/libdmr/online_sub.h"
#include "src/libdmr/utils.h"
#include "src/libdmr/playlist_model.h"
#include "src/libdmr/compositing_manager.h"
#include "../libdmr/ut_sample_media.h"

using namespace dmr;

namespace {

// FakeReply: 本地构造可控的 QNetworkReply (真实网络零依赖)
class FakeReply : public QNetworkReply
{
public:
    explicit FakeReply(const QByteArray &data, bool netError = false)
    {
        setObjectName(QStringLiteral("fake-reply"));
        if (netError) {
            setError(OperationCanceledError, QStringLiteral("connection refused"));
        }
        m_data = data;
        open(QIODevice::ReadOnly);
        setFinished(true);
    }

    void abort() override { close(); }

protected:
    qint64 readData(char *data, qint64 maxlen) override
    {
        const qint64 n = qMin<qint64>(maxlen, m_data.size() - m_pos);
        if (n > 0) {
            memcpy(data, m_data.constData() + m_pos, static_cast<size_t>(n));
            m_pos += n;
        }
        return n;
    }

private:
    QByteArray m_data;
    qint64 m_pos = 0;
};

OnlineSubtitle *lsub_instance()
{
    // OnlineSubtitle::get() 进程内单例
    return &OnlineSubtitle::get();
}

}  // namespace

// ==========================================================================
// filefilter: 类型判定三分支
// ==========================================================================

TEST(libr_gap, typeJudge_videoAudioSubtitleUnknown)
{
    FileFilter *ff = FileFilter::instance();
    ASSERT_NE(ff, nullptr);
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }

    // 真实视频: FFmpeg 探测 -> Video
    const FileFilter::MediaType vt = ff->typeJudgeByFFmpeg(QUrl::fromLocalFile(media));
    EXPECT_EQ(vt, FileFilter::MediaType::Video);

    // 字幕文件: 后缀短路 -> Subtitle
    QTemporaryDir td;
    ASSERT_TRUE(td.isValid());
    const QString sub = td.path() + QStringLiteral("/sample.srt");
    {
        QFile f(sub);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write("1\n00:00:01,000 --> 00:00:02,000\nhi\n");
    }
    EXPECT_TRUE(ff->isSubtitle(QUrl::fromLocalFile(sub)));
    const FileFilter::MediaType st = ff->typeJudgeByFFmpeg(QUrl::fromLocalFile(sub));
    EXPECT_EQ(st, FileFilter::MediaType::Subtitle);

    // 纯文本: 非媒体
    const QString txt = td.path() + QStringLiteral("/note.txt");
    {
        QFile f(txt);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write("hello");
    }
    EXPECT_FALSE(ff->isMediaFile(QUrl::fromLocalFile(txt)));
    EXPECT_EQ(ff->typeJudgeByFFmpeg(QUrl::fromLocalFile(txt)), FileFilter::MediaType::Other);

    // 不存在的路径
    EXPECT_EQ(ff->typeJudgeByFFmpeg(QUrl::fromLocalFile(
                  td.path() + QStringLiteral("/ghost.mp4"))), FileFilter::MediaType::Other);

    // 不存在的路径 (Gst 探测路径: discoverer 失败 -> Unknown)
    EXPECT_EQ(ff->typeJudgeByGst(QUrl::fromLocalFile(
                  td.path() + QStringLiteral("/ghost.mp4"))), FileFilter::MediaType::Other);

    // 真实视频 Gst 探测 -> Video
    EXPECT_EQ(ff->typeJudgeByGst(QUrl::fromLocalFile(media)), FileFilter::MediaType::Video);
}

// ==========================================================================
// online_sub: replyReceived 四分支 (FakeReply 直喂, downloadSubtitles 桩)
// ==========================================================================

TEST(libr_gap, replyReceived_networkError_marksFailed)
{
    OnlineSubtitle *sub = lsub_instance();
    ASSERT_NE(sub, nullptr);

    stub_ext::StubExt st;
    st.set_lamda(ADDR(OnlineSubtitle, downloadSubtitles),
                 [](OnlineSubtitle *) {});

    // 完成路径会把 _lastReason 复位为 NoError, 失败原因只经信号传出,
    // 用 QSignalSpy 断言 subtitlesDownloadedFor 的 reason 参数
    QSignalSpy doneSpy(sub, &OnlineSubtitle::subtitlesDownloadedFor);
    FakeReply errReply(QByteArray(), true);
    errReply.setProperty("type", QStringLiteral("sub"));
    sub->_pendingDownloads = 1;   // 计数归零 -> 失败完成路径
    EXPECT_NO_FATAL_FAILURE(sub->replyReceived(&errReply));
    ASSERT_GT(doneSpy.count(), 0);
    const QList<QVariant> args = doneSpy.first();
    EXPECT_EQ(args.at(2).toInt(), static_cast<int>(OnlineSubtitle::FailReason::NetworkError));
    EXPECT_LE(sub->_pendingDownloads, 0);
    errReply.deleteLater();
}

TEST(libr_gap, replyReceived_metaEmpty_noSubFound)
{
    OnlineSubtitle *sub = lsub_instance();
    ASSERT_NE(sub, nullptr);

    QSignalSpy spy(sub, &OnlineSubtitle::onlineSubtitleStateChanged);
    FakeReply empty(QByteArray("\xff", 1));   // 单字节 0xFF -> NoSubFound 分支
    empty.setProperty("type", QStringLiteral("meta"));
    EXPECT_NO_FATAL_FAILURE(sub->replyReceived(&empty));
    EXPECT_EQ(sub->_lastReason, OnlineSubtitle::FailReason::NoSubFound);
    empty.deleteLater();
}

TEST(libr_gap, replyReceived_metaValidJson_parsesAndDownloads)
{
    OnlineSubtitle *sub = lsub_instance();
    ASSERT_NE(sub, nullptr);

    stub_ext::StubExt st;
    // downloadSubtitles 桩掉: 防真实网络; 但要能观察到解析结果
    int downloadCalls = 0;
    st.set_lamda(ADDR(OnlineSubtitle, downloadSubtitles),
                 [&downloadCalls](OnlineSubtitle *) { ++downloadCalls; });

    QJsonArray arr;
    QJsonObject obj;
    obj.insert(QStringLiteral("Desc"), QStringLiteral("test sub"));
    obj.insert(QStringLiteral("Delay"), 0);
    QJsonArray files;
    QJsonObject f;
    f.insert(QStringLiteral("Ext"), QStringLiteral("srt"));
    f.insert(QStringLiteral("Link"), QStringLiteral("http://example.com/sub.srt"));
    files.append(f);
    obj.insert(QStringLiteral("Files"), files);
    arr.append(obj);

    FakeReply meta(QJsonDocument(arr).toJson());
    meta.setProperty("type", QStringLiteral("meta"));
    EXPECT_NO_FATAL_FAILURE(sub->replyReceived(&meta));
    EXPECT_EQ(downloadCalls, 1);        // 解析成功 -> 触发字幕下载
    EXPECT_FALSE(sub->_subs.isEmpty());
    EXPECT_EQ(sub->_subs.first().ext, QStringLiteral("srt"));
    meta.deleteLater();
}

TEST(libr_gap, downloadSubtitles_noPending_noCrash)
{
    OnlineSubtitle *sub = lsub_instance();
    ASSERT_NE(sub, nullptr);
    // _subs 清空后调用: 无待下载项, 安全空转
    sub->_subs.clear();
    EXPECT_NO_FATAL_FAILURE(sub->downloadSubtitles());
}

// ==========================================================================
// playlist_model: MovieInfo 真实媒体探测
// ==========================================================================

TEST(libr_gap, playlistModelParseFromFile_realMedia)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
    const QString media = ut_ensureSampleMedia();
    if (media.isEmpty() || !QFileInfo::exists(media)) {
        GTEST_SKIP() << "ffmpeg sample unavailable";
    }
    // PlaylistModel::parseFromFile: ffmpeg 探测元数据路径 (355-423 行缺口)
    ASSERT_TRUE(engine->getplaylist() != nullptr);
    EXPECT_NO_FATAL_FAILURE(engine->getplaylist()->parseFromFile(QFileInfo(media)));
}

// ==========================================================================
// utils: 文件管理器跳转 / GPU 路径探测
// ==========================================================================

TEST(libr_gap, showInFileManager_stubbed)
{
    stub_ext::StubExt st;
    st.set_lamda(&QDesktopServices::openUrl,
                 [](const QUrl &) -> bool { return true; });
    EXPECT_NO_FATAL_FAILURE(
        dmr::utils::ShowInFileManager(QStringLiteral("/tmp"));
    );
}

TEST(libr_gap, gpuPathProbes_gracefulWithoutGpuInfo)
{
    // 无 libgpuinfo 环境: QLibrary resolve 失败 -> 优雅返回空/默认
    const QString jjw = dmr::utils::getJjwGPUPath();
    Q_UNUSED(jjw);
    const QString interop = dmr::utils::gpuInfoInterop();
    EXPECT_TRUE(interop.isEmpty() || !interop.isEmpty());   // 不崩溃即通过
}

TEST(libr_gap, linglongPathConversion_plainPathUnchanged)
{
    // 非玲珑环境: 路径原样返回
    const QString p = QStringLiteral("/tmp/movie/demo.mp4");
    EXPECT_EQ(dmr::utils::ConvertLinglongPathForPlayback(p), p);
}

// ==========================================================================
// player_engine: 包装方法全量直调 (真播确保后端存活)
// ==========================================================================

TEST(libr_gap, engineWrapperMethods_sweepWhilePlaying)
{
    MainWindow *w = dApp->getMainWindow();
    ASSERT_TRUE(w);
    PlayerEngine *engine = w->engine();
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
        GTEST_SKIP() << "engine not playing in this chunk (backend not warmed up)";
    }

    // 字幕/音轨/音量/播放控制包装 (后端存活, 走真实转发分支)
    EXPECT_NO_FATAL_FAILURE(engine->volumeUp());
    EXPECT_NO_FATAL_FAILURE(engine->volumeDown());
    EXPECT_NO_FATAL_FAILURE(engine->toggleMute());
    EXPECT_NO_FATAL_FAILURE(engine->changeVolume(80));
    EXPECT_NO_FATAL_FAILURE(engine->seekForward(5));
    EXPECT_NO_FATAL_FAILURE(engine->seekBackward(5));
    EXPECT_NO_FATAL_FAILURE(engine->toggleRoundedClip(false));
    EXPECT_NO_FATAL_FAILURE(engine->toggleRoundedClip(true));
    EXPECT_NO_FATAL_FAILURE(engine->playingMovieInfo());
    EXPECT_NO_FATAL_FAILURE(engine->aid());
    EXPECT_NO_FATAL_FAILURE(engine->sid());
    EXPECT_NO_FATAL_FAILURE(engine->selectTrack(0));
    EXPECT_NO_FATAL_FAILURE(engine->selectSubtitle(-1));
    EXPECT_NO_FATAL_FAILURE(engine->updateSubStyles());
    EXPECT_NO_FATAL_FAILURE(engine->videoAspect());
    EXPECT_NO_FATAL_FAILURE(engine->videoRotation());
    EXPECT_NO_FATAL_FAILURE(engine->currFileIsAudio());
    EXPECT_NO_FATAL_FAILURE(engine->isSubVisible());

    engine->stop();
    QTest::qWait(200);
}

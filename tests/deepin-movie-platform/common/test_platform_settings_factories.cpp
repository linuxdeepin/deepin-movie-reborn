// Copyright (C) 2026 Deepin Technology Co., Ltd. <support@deepin.org>
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Platform_MainWindow settings 工厂句柄直调 (UT-movie-t20 第三批):
// createSelectableLineEditOptionHandle(131 行)/createEffectOptionHandle(7 行)
// 等为 platform_mainwindow.cpp 的 static 函数, DTK 仅在 exec 时构建内容页,
// 只能经 AddrAny 直调。要点:
//   * AddrAny 必须用带参构造(经 /proc/self/maps 解析 PIE 运行时基址),
//     默认构造 baseaddr=0 会跳进未映射内存
//   * 返回值是匹配数量(>0 成功), 不是错误码
//   * 正则锚定 "^name[[:space:]]*(", 否则会命中同名 gtest 测试体符号

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QPushButton>
#include <DSettingsOption>

#include "stub/addr_any.h"

#define protected public
#define private public
#include "src/common/platform/platform_mainwindow.h"
#undef private
#undef protected
#include "application.h"

using namespace dmr;

namespace {

typedef QWidget *(*PfFactory)(QObject *);

QWidget *pf_callFactory(const char *symbolRegex, QObject *option)
{
    AddrAny any("deepin-movie-platform-test");
    std::map<std::string, void *> out;
    int rc = any.get_local_func_addr_symtab(symbolRegex, out);
    if (rc <= 0 || out.empty()) {
        out.clear();
        rc = any.get_global_func_addr_symtab(symbolRegex, out);
    }
    if (rc <= 0 || out.empty()) {
        printf("[pf] symbol not resolved: %s (rc=%d)\n", symbolRegex, rc);
        return nullptr;
    }
    auto fn = reinterpret_cast<PfFactory>(out.begin()->second);
    return fn(option);
}

DSettingsOption *pf_makeOption(const QString &name, const QVariant &value)
{
    auto *opt = new DSettingsOption;
    opt->setProperty("name", name);
    opt->setValue(value);
    return opt;
}

}  // namespace

TEST(pf_factories, selectableLineEditHandle_directCall)
{
    QWidget *w1 = pf_callFactory("^createSelectableLineEditOptionHandle[[:space:]]*(",
                                 pf_makeOption(QStringLiteral("截图目录"), QStringLiteral("/tmp")));
    ASSERT_NE(w1, nullptr);
    if (auto *btn = w1->findChild<QPushButton *>()) {
        EXPECT_NO_FATAL_FAILURE(btn->click());
        QTest::qWait(30);
    }
    delete w1;
}

TEST(pf_factories, comboboxHandles_directCall)
{
    QWidget *w2 = pf_callFactory("^createVoOptionHandle[[:space:]]*(",
                                 pf_makeOption(QStringLiteral("视频输出"), 0));
    EXPECT_NE(w2, nullptr);
    delete w2;

    QWidget *w3 = pf_callFactory("^createEffectOptionHandle[[:space:]]*(",
                                 pf_makeOption(QStringLiteral("渲染效果"), 0));
    EXPECT_NE(w3, nullptr);
    delete w3;

    QWidget *w4 = pf_callFactory("^createDecodeOptionHandle[[:space:]]*(",
                                 pf_makeOption(QStringLiteral("解码器"), 0));
    EXPECT_NE(w4, nullptr);
    delete w4;
}

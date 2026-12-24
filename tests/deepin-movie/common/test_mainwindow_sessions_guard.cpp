// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Test: MainWindow constructor empty ListSessions guard (commit 296b1f7c)
//
// Verifies that when logind ListSessions returns an empty list (simulated by
// stubbing QDBusAbstractInterface::callWithArgumentList to return a DBus
// error), the MainWindow constructor does not crash. Before the fix,
// reply.value().last() on an empty SessionInfoList triggered
// Q_ASSERT_X("!isEmpty()") in qlist.h → SIGABRT.
//
// Stub decision:
//   callee: QDBusAbstractInterface::callWithArgumentList
//   method: ADDR (non-virtual, public, non-inline — defined in Qt6DBus .so)
//   reason: QDBusInterface::call("ListSessions") is inline → calls doCall →
//           callWithArgumentList; stubbing callWithArgumentList intercepts
//           the call chain, returning an error reply that yields an empty
//           SessionInfoList via QDBusPendingReply::value().
//   callee: CompositingManager::isMpvExists
//   method: ADDR (static, non-inline)
//   reason: existing test pattern (test_mainwindow.cpp GStreamer suite) —
//           ensures mpv backend probe returns true so constructor path
//           reaches the ListSessions code without early exit.

#include <gtest/gtest.h>
#include <QtTest>
#include <QTest>
#include <QtDBus>
#include <QDBusInterface>
#include <QDBusAbstractInterface>
#include <QDBusMessage>
#include <QDBusError>

#define protected public
#define private public
#include "src/libdmr/player_engine.h"
#include "src/common/mainwindow.h"
#undef protected
#undef private

#include "application.h"
#include "stub/stub.h"
#include "stub/stub_function.h"

using namespace dmr;

// Stub: QDBusAbstractInterface::callWithArgumentList → return error message.
// Simulates logind service unavailable (container/slim environment), causing
// QDBusPendingReply::value() to return an empty SessionInfoList.
static QDBusMessage callWithArgumentList_error_stub()
{
    return QDBusMessage::createError(QDBusError::ServiceUnknown,
                                     "test: logind ListSessions unavailable");
}

TEST(MainWindowListSessions, ConstructorNoCrashOnEmptyList)
{
    Stub stub;
    stub.set(ADDR(CompositingManager, isMpvExists), StubFunc::isMpvExists_stub);
    stub.set(ADDR(QDBusAbstractInterface, callWithArgumentList),
             callWithArgumentList_error_stub);

    QTest::qWait(500);

    // Constructor calls m_pDBus->call("ListSessions") → stub returns error →
    // reply.value() returns empty SessionInfoList → isEmpty() check prevents
    // .last() crash (the fix in commit 296b1f7c).
    MainWindow *mw = new MainWindow();

    // If we reach here, the constructor completed without SIGABRT.
    ASSERT_NE(mw, nullptr);
    ASSERT_NE(mw->m_pDBus, nullptr);

    stub.reset(ADDR(CompositingManager, isMpvExists));
    stub.reset(ADDR(QDBusAbstractInterface, callWithArgumentList));

    mw->close();
    delete mw;

    QTest::qWait(200);
}

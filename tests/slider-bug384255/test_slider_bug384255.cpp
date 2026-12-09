// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Bug-driven UT for PMS 384255 (播放视频拖动进度条卡顿).
//
// Root cause: DMRSlider::mouseReleaseEvent (src/widgets/slider.cpp:56) calls
// QWidget::mouseReleaseEvent(e) instead of DSlider::mouseReleaseEvent(e).
// QWidget::mouseReleaseEvent does not forward the event to DSlider's internal
// QSlider child, so QAbstractSlider::sliderReleased is never emitted.
// The connected slot (slotSliderReleased → seekAbsolute) never fires,
// and playback position does not jump after a drag-release.
//
// Bug status: 未解决 → 用例须失败复现bug.
// The test EXPECTS sliderReleased to be emitted on mouse release; it FAILS
// while the bug is present (signal count 0 ≠ expected 1).
//
// PMS: 384255
// Issue: V-10499

#include <gtest/gtest.h>
#include <QApplication>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QGuiApplication>
#include <QScreen>

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define protected public
#define private public
#include "src/widgets/slider.h"
#undef private
#undef protected

using namespace dmr;

/*
 * Branch list for mouseReleaseEvent (src/widgets/slider.cpp:56):
 * B1: m_bDown == true  → clear m_bDown + QWidget::mouseReleaseEvent(e)
 *                        | case: MouseRelease_EmitsSliderReleased_WhenDown
 *                        | BUG: should call DSlider::mouseReleaseEvent(e);
 *                        |       QWidget bypasses internal QSlider forwarding,
 *                        |       so sliderReleased is never emitted.
 * B2: m_bDown == false → no-op (early return)
 *                        | case: MouseRelease_NoSignalWhenNotDown
 *
 * Additional: mousePressEvent has the same bug pattern (QWidget:: instead
 * of DSlider::), so sliderPressed is also never emitted.
 *             | case: MousePress_EmitsSliderPressed_WhenLeftButton
 */

namespace {

struct Bug384255Fixture {
    DMRSlider slider{nullptr};

    Bug384255Fixture()
    {
        slider.setMinimum(0);
        slider.setMaximum(100);
        slider.setValue(50);
        slider.resize(200, 20);
    }
};

} // namespace

// --- B1: Press then release → sliderReleased SHOULD be emitted ---------------
// This test reproduces PMS 384255: because mouseReleaseEvent calls
// QWidget::mouseReleaseEvent instead of DSlider::mouseReleaseEvent, the
// internal slider never receives the release, so sliderReleased is never
// emitted. The test EXPECTS the correct behavior (signal emitted) and
// therefore FAILS while the bug is present.
TEST(slider_bug384255, MouseRelease_EmitsSliderReleased_WhenDown)
{
    // Arrange
    Bug384255Fixture fx;
    QSignalSpy releasedSpy(&fx.slider, &DMRSlider::sliderReleased);
    ASSERT_TRUE(releasedSpy.isValid());

    // Press to set m_bDown = true (simulates user dragging the progress bar)
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(50, 10),
                      QPointF(50, 10), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(&fx.slider, &press);
    ASSERT_TRUE(fx.slider.m_bDown);

    // Act — release the mouse button
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(50, 10),
                        QPointF(50, 10), Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(&fx.slider, &release);

    // Assert
    EXPECT_FALSE(fx.slider.m_bDown);
    // BUG 384255: sliderReleased is never emitted because QWidget::mouseReleaseEvent
    // bypasses DSlider's internal QSlider forwarding. Expected 1, actual 0.
    EXPECT_EQ(releasedSpy.count(), 1);
}

// --- B1 additional: sliderPressed SHOULD also be emitted on press ------------
// mousePressEvent has the same bug pattern (QWidget::mousePressEvent instead
// of DSlider::mousePressEvent), so sliderPressed is also never emitted.
// This test documents that the press path is equally broken.
TEST(slider_bug384255, MousePress_EmitsSliderPressed_WhenLeftButton)
{
    // Arrange
    Bug384255Fixture fx;
    QSignalSpy pressedSpy(&fx.slider, &DMRSlider::sliderPressed);
    ASSERT_TRUE(pressedSpy.isValid());

    // Act
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(50, 10),
                      QPointF(50, 10), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(&fx.slider, &press);

    // Assert
    EXPECT_TRUE(fx.slider.m_bDown);
    // BUG 384255: sliderPressed is never emitted because QWidget::mousePressEvent
    // bypasses DSlider's internal QSlider forwarding. Expected 1, actual 0.
    EXPECT_EQ(pressedSpy.count(), 1);
}

// --- B2: Release without prior press → no-op, no signal ----------------------
// This is a negative control: when m_bDown is false, mouseReleaseEvent does
// nothing and correctly emits no signal. This test PASSES regardless of the bug.
TEST(slider_bug384255, MouseRelease_NoSignalWhenNotDown)
{
    // Arrange
    Bug384255Fixture fx;
    QSignalSpy releasedSpy(&fx.slider, &DMRSlider::sliderReleased);
    ASSERT_TRUE(releasedSpy.isValid());
    ASSERT_FALSE(fx.slider.m_bDown);

    // Act — release without prior press
    QMouseEvent orphan(QEvent::MouseButtonRelease, QPointF(50, 10),
                       QPointF(50, 10), Qt::LeftButton, Qt::NoButton,
                       Qt::NoModifier);
    QApplication::sendEvent(&fx.slider, &orphan);

    // Assert
    EXPECT_FALSE(fx.slider.m_bDown);
    EXPECT_EQ(releasedSpy.count(), 0);
}

// --- main: minimal QApplication, no MainWindow -------------------------------
// The full test binaries (deepin-movie-test etc.) crash during MainWindow
// initialization in this environment. This standalone target creates only a
// QApplication and tests DMRSlider directly, avoiding the crash.
extern "C" void __gcov_dump(void);

static void crashHandler(int sig) {
    fprintf(stderr, "\n=== Crash detected (signal %d), flushing coverage data ===\n", sig);
    __gcov_dump();
    _exit(128 + sig);
}

int main(int argc, char *argv[])
{
    signal(SIGSEGV, crashHandler);
    signal(SIGABRT, crashHandler);
    signal(SIGFPE, crashHandler);

    // Force offscreen platform so no windows appear on the desktop.
    qputenv("QT_QPA_PLATFORM", "offscreen");

    QApplication app(argc, argv);
    app.setAttribute(Qt::AA_Use96Dpi, true);

    setlocale(LC_NUMERIC, "C");

    testing::GTEST_FLAG(output) = "xml:./report/test_slider_bug384255.xml";
    testing::InitGoogleTest(&argc, argv);
    int ret = RUN_ALL_TESTS();

    // Flush coverage and bypass Qt static teardown (not crash-safe with
    // QInputEvent objects created during tests — Qt 6.8 offscreen exit crash).
    __gcov_dump();
    fflush(nullptr);
    _exit(ret == 0 ? 0 : 1);
}

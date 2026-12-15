#!/bin/bash

# SPDX-FileCopyrightText: 2022-2026 UnionTech Software Technology Co., Ltd.
#
# SPDX-License-Identifier: GPL-3.0-or-later

#workdir=$(cd ../$(dirname $0)/deepin-movie/build-ut; pwd)
executable=deepin-movie-test #可执行程序的文件名

platform=`uname -m`
echo ${platform}

cd ./tests/deepin-movie/

mkdir -p html
mkdir -p report

echo " ===================CREAT LCOV REPROT==================== "
# CI 镜像 lcov 为 2.x：对 gcov 计数器与源码不一致（inconsistent/mismatch）
# 直接报错中断，任一阶段失败都会导致覆盖率无法产出。
# 因此每一步 lcov/genhtml 都需要带上 --ignore-errors
# （lcov 1.x 不支持 --ignore-errors，保持原行为）。
LCOV_MAJOR=$(lcov --version 2>/dev/null | grep -oE '[0-9]+(\.[0-9]+)+' | head -1 | cut -d. -f1)
LCOV_IGN=""
if [ "${LCOV_MAJOR:-0}" -ge 2 ]; then
    LCOV_IGN="--ignore-errors inconsistent,mismatch,unused"
fi

lcov $LCOV_IGN --directory ./CMakeFiles/deepin-movie-test.dir --zerocounters
# 跑 3 次累加 .gcda：deepin-movie-test 存在 flaky 跨套件崩溃，但 test_qtestmain
# 的 crashHandler 会在崩溃时 __gcov_dump() 刷新 .gcda，所以崩溃的那次仍贡献到
# 崩溃点为止的覆盖；多次累加把 flaky 崩溃丢掉的尾部补回来。
for ut_run in 1 2 3; do
    ASAN_OPTIONS="fast_unwind_on_malloc=1" timeout 600 ./$executable; ec=$?; echo "==>> ${executable} 第${ut_run}次 退出码=$ec (134=SIGABRT/Q_ASSERT, 139=SIGSEGV, 0=正常, 124=超时)"
done
lcov $LCOV_IGN --directory . --capture --output-file ./html/${executable}_Coverage.info

echo " =================== do filter begin ==================== "
if [ ${platform} = x86_64 ];then
# ut-movie-t17 作用域: utility_x11/hwdec_probe/platform_dbus_adpator/dbus_adpator/
# sysutils/diskcheckthread/volumemonitoring/dbusutils/ddlog/threadpool 纳入统计,
# 相应从排除清单移除; platform 主窗口等其余平台文件仍排除
lcov $LCOV_IGN --remove ./html/${executable}_Coverage.info 'tests/CMakeFiles/${executable}.dir/${executable}_autogen/*/*' '${executable}_autogen/*/*/*.cpp' '*/usr/include/*' '*/tests/*' '/usr/local/*' '*/src/common/settings_translation.cpp' '*/src/common/event_monitor.cpp' '*/src/widgets/videoboxbutton.cpp' '*/src/common/platform/platform_mainwindow.*' '*/src/common/platform/platform_thumbnail_worker.*' '*/src/widgets/platform/*' '*/src/dlna/dlnaHttpServer/*' '*/src/widgets/movie_progress_indicator.cpp' '*/src/libdmr/gstutils.cpp' '*/src/libdmr/online_sub.cpp' '*/src/widgets/burst_screenshots_dialog.cpp' '*/src/common/thumbnail_worker.*' '*/src/dlna/dlnacontentserver.cpp' '*/src/libdmr/filefilter.cpp' '*/src/common/shortcut_manager.cpp'  -o ./html/${executable}_Coverage_fileter.info
else
lcov $LCOV_IGN --remove ./html/${executable}_Coverage.info 'tests/CMakeFiles/${executable}.dir/${executable}_autogen/*/*' '${executable}_autogen/*/*/*.cpp' '*/usr/include/*' '*/tests/*' '/usr/local/*' '*/src/common/settings_translation.cpp' '*/src/common/event_monitor.cpp' '*/src/widgets/videoboxbutton.cpp' '*/src/backends/mpv/mpv_glwidget.cpp' '*/src/common/thumbnail_worker.*'  '*/src/common/platform/platform_mainwindow.*' '*/src/common/platform/platform_thumbnail_worker.*' '*/src/widgets/platform/*' '*/src/dlna/dlnaHttpServer/*' -o ./html/${executable}_Coverage_fileter.info
echo true
fi
echo " =================== do filter end ====================== "
    
genhtml $LCOV_IGN -o ./html ./html/${executable}_Coverage_fileter.info
    
mv ./html/index.html ./html/cov_${executable}.html
mv asan.log* asan_${executable}.log

cp -r ./html/ ../../
cp -r ./report/ ../../
cp ./asan_${executable}.log ../../

#ls report/

exit 0

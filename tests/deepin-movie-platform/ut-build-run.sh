#!/bin/bash

# SPDX-FileCopyrightText: 2022-2026 UnionTech Software Technology Co., Ltd.
#
# SPDX-License-Identifier: GPL-3.0-or-later

executable=deepin-movie-platform-test #可执行程序的文件名

platform=`uname -m`
echo ${platform}

cd ./tests/deepin-movie-platform/

mkdir -p html
mkdir -p report
rm -fr /data/source/deepin-movie-reborn/movie/play.conf
cp ../../../tests/deepin-movie-platform/play.conf /data/source/deepin-movie-reborn/movie/play.conf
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

lcov $LCOV_IGN --directory ./CMakeFiles/deepin-movie-platform-test.dir --zerocounters
# 跑 3 次累加 .gcda（不在中间 zerocounters）。覆盖率构建（无 ASan）下偶发
# SIGSEGV/SIGABRT，但 test_qtestmain.cpp 的 crashHandler 会调 __gcov_dump()
# 刷新 .gcda 后 _exit()，所以崩溃的那次仍贡献到崩溃点为止的覆盖；多次累加可
# 把 flaky 崩溃丢掉的尾部补回来，使覆盖率结果稳定、不依赖某一次是否崩。
for ut_run in 1 2 3; do
    ASAN_OPTIONS="fast_unwind_on_malloc=1" ./$executable || true
done
lcov $LCOV_IGN --directory . --capture --output-file ./html/${executable}_Coverage.info
rm -fr /data/source/deepin-movie-reborn/movie/play.conf

echo " =================== do filter begin ==================== "
if [ ${platform} = x86_64 ];then 
lcov $LCOV_IGN --remove ./html/${executable}_Coverage.info 'tests/CMakeFiles/${executable}.dir/${executable}_autogen/*/*' '${executable}_autogen/*/*/*.cpp' '*/usr/include/*' '*/tests/*' '/usr/local/*' '*/src/common/utility_x11.*' '*/src/common/settings_translation.cpp' '*/src/common/event_monitor.cpp' '*/src/widgets/videoboxbutton.cpp' '*/src/common/hwdec_probe.*' '*/src/backends/mpv/mpv_glwidget.cpp' '*/src/common/thumbnail_worker.*' '*/src/common/mainwindow.*' '*/src/common/dbus_adpator.*' '*/src/common/dmr_setting.*' '*/src/widgets/animationlabel.*' '*/src/widgets/movie_progress_indicator.*' '*/src/widgets/notification_widget.*' '*/src/widgets/playlist_widget.*' '*/src/widgets/toolbox_proxy.*' '*/src/widgets/volumeslider.*' -o ./html/${executable}_Coverage_fileter.info
else
lcov $LCOV_IGN --remove ./html/${executable}_Coverage.info 'tests/CMakeFiles/${executable}.dir/${executable}_autogen/*/*' '${executable}_autogen/*/*/*.cpp' '*/usr/include/*' '*/tests/*' '/usr/local/*' '*/src/common/utility_x11.*' '*/src/common/settings_translation.cpp' '*/src/common/event_monitor.cpp' '*/src/widgets/videoboxbutton.cpp' '*/src/backends/mpv/mpv_glwidget.cpp' '*/src/common/platform/thumbnail_worker.*'  '*/src/common/thumbnail_worker.*' '*/src/common/mainwindow.*' '*/src/common/dbus_adpator.*' '*/src/common/dmr_setting.*' '*/src/widgets/animationlabel.*' '*/src/widgets/movie_progress_indicator.*' '*/src/widgets/notification_widget.*' '*/src/widgets/playlist_widget.*' '*/src/widgets/toolbox_proxy.*' '*/src/widgets/volumeslider.*'  -o ./html/${executable}_Coverage_fileter.info
echo true
fi

echo " =================== do filter end ====================== "
    
genhtml $LCOV_IGN -o ./html ./html/${executable}_Coverage_fileter.info
    
mv ./html/index.html ./html/cov_${executable}.html
mv asan.log* asan_${executable}.log

cp -r ./html/ ../../
cp -r ./report/ ../../
cp ./asan_${executable}.log ../../

//ls report/

exit 0

# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# game 模式没显式给 S2A_ANDROID_CODEC_LIBS 时，按 android/codecs/build.sh 的缓存约定找四份编解码静态库。
# 静态服务（S2A_CS_SERVICES=static）不探测：cs/build.sh 已把本次刚编的四份写进 link.txt（并核过恰好四份），
# 链接时随 link.txt 一起进来。缓存目录名是配方哈希，按名排序取最后一个是任意一代；再把它加到链接行
# 最前面，旧一代的定义会先被链接器选中。
function(s2a_android_codec_archives out _codec_cache)
    if(S2A_CS_SERVICES STREQUAL "static")
        message(STATUS "Android game mode: codec archives come from cs/build.sh link.txt (static services)")
        return()
    endif()
    file(GLOB _avc "${_codec_cache}/codecs/*/libs2a_avc.a")
    file(GLOB _opus "${_codec_cache}/codecs/*/s2a-*/libs2a_opus.a")
    file(GLOB _vpx "${_codec_cache}/codecs/*/s2a-*/libs2a_vpx.a")
    file(GLOB _dav1d "${_codec_cache}/codecs/*/s2a-*/libs2a_dav1d.a")
    if(_avc AND _opus AND _vpx AND _dav1d)
        list(SORT _avc)
        list(SORT _opus)
        list(SORT _vpx)
        list(SORT _dav1d)
        list(GET _avc -1 _avc)
        list(GET _opus -1 _opus)
        list(GET _vpx -1 _vpx)
        list(GET _dav1d -1 _dav1d)
        set(${out} "${_avc};${_opus};${_vpx};${_dav1d}" PARENT_SCOPE)
        message(STATUS "Android game mode: codec archives auto-detected: ${_avc};${_opus};${_vpx};${_dav1d}")
    else()
        message(WARNING "Android game mode: no complete codec archive set under ${_codec_cache}/codecs; run android/codecs/build.sh or pass -DS2A_ANDROID_CODEC_LIBS=\"a;b;c;d\" (link will fail with undefined avc/opus/vpx symbols)")
    endif()
endfunction()

# dav1d 垫片（services/dav1d/s2a_av1.c）只被直连视频解码（graphics/nvn/gfx/nvn/nvn2_codec.c）按弱符号引用：ELF 链接器不为弱引用
#   从静态库取成员，链了 libs2a_dav1d.a 也取不进来，s2a_av1_open 停在 NULL，AV1 片头每包只出一帧不写像素的图。
#   链接输入里有 libs2a_dav1d.a 时用 -u 把垫片目标文件拉进来（它一个目标文件定义全部 s2a_av1_*，dav1d_* 随之从同一归档取入）。
#   没有这份归档（只做链接门禁的配置）不加：弱引用照旧落空，不让链接红。
function(s2a_android_codec_force_shims target inputs)
    foreach(_input IN LISTS inputs)
        get_filename_component(_name "${_input}" NAME)
        if(_name STREQUAL "libs2a_dav1d.a")
            target_link_options(${target} PRIVATE "LINKER:-u,s2a_av1_open")
            message(STATUS "Android game mode: dav1d shim forced in from ${_input}")
            return()
        endif()
    endforeach()
endfunction()

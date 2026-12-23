//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//! Relocatable pkg-config (.pc) and CMake (ChakraCoreConfig.cmake) metadata
//! generators shared by the macOS (build.zig), Linux (tools/build/linux.zig),
//! and Windows (tools/build/windows.zig) build graphs.

const std = @import("std");

pub const version = "1.13.0";

pub const Platform = enum {
    darwin,
    linux,
    windows,
};

pub fn chakracorePc(platform: Platform) []const u8 {
    return switch (platform) {
        .darwin =>
        \\prefix=${pcfiledir}/../..
        \\exec_prefix=${prefix}
        \\libdir=${exec_prefix}/lib
        \\includedir=${prefix}/include
        \\
        \\Name: ChakraCore
        \\Description: ChakraCore JavaScript Engine (JsRT C ABI)
        \\Version: 1.13.0
        \\Cflags: -I${includedir}
        \\Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraCore
        \\Libs.private: -framework CoreFoundation -framework Security -licuuc -licui18n -licudata -lc++ -lpthread -lm
        \\
        ,
        .linux =>
        \\prefix=${pcfiledir}/../..
        \\exec_prefix=${prefix}
        \\libdir=${exec_prefix}/lib
        \\includedir=${prefix}/include
        \\
        \\Name: ChakraCore
        \\Description: ChakraCore JavaScript Engine (JsRT C ABI)
        \\Version: 1.13.0
        \\Cflags: -I${includedir}
        \\Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraCore
        \\Libs.private: -licuuc -licui18n -licudata -lpthread -ldl -lm
        \\
        ,
        .windows =>
        \\prefix=${pcfiledir}/../..
        \\exec_prefix=${prefix}
        \\libdir=${exec_prefix}/lib
        \\includedir=${prefix}/include
        \\
        \\Name: ChakraCore
        \\Description: ChakraCore JavaScript Engine (JsRT C ABI)
        \\Version: 1.13.0
        \\Cflags: -I${includedir}
        \\Libs: -L${libdir} -lChakraCore
        \\Libs.private: -licuuc -licuin -lkernel32 -luser32 -lole32 -loleaut32 -ladvapi32 -luuid -lbcrypt -lwinmm -lshlwapi -lrpcrt4 -lversion -ldbghelp -lcabinet -lruntimeobject
        \\
        ,
    };
}

pub fn nodeapiPc(platform: Platform) []const u8 {
    return switch (platform) {
        .darwin =>
        \\prefix=${pcfiledir}/../..
        \\exec_prefix=${prefix}
        \\libdir=${exec_prefix}/lib
        \\includedir=${prefix}/include
        \\
        \\Name: ChakraCore Node-API
        \\Description: ChakraCore Node-API v10 Provider and Host Embedding C ABI
        \\Version: 1.13.0
        \\Requires: chakracore = 1.13.0
        \\Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi
        \\Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraNodeApi
        \\Libs.private: -lc++ -lpthread -lm
        \\
        ,
        .linux =>
        \\prefix=${pcfiledir}/../..
        \\exec_prefix=${prefix}
        \\libdir=${exec_prefix}/lib
        \\includedir=${prefix}/include
        \\
        \\Name: ChakraCore Node-API
        \\Description: ChakraCore Node-API v10 Provider and Host Embedding C ABI
        \\Version: 1.13.0
        \\Requires: chakracore = 1.13.0
        \\Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi
        \\Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraNodeApi
        \\Libs.private: -lpthread -ldl -lm
        \\
        ,
        .windows =>
        \\prefix=${pcfiledir}/../..
        \\exec_prefix=${prefix}
        \\libdir=${exec_prefix}/lib
        \\includedir=${prefix}/include
        \\
        \\Name: ChakraCore Node-API
        \\Description: ChakraCore Node-API v10 Provider and Host Embedding C ABI
        \\Version: 1.13.0
        \\Requires: chakracore = 1.13.0
        \\Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi
        \\Libs: -L${libdir} -lChakraNodeApi
        \\Libs.private: -lkernel32
        \\
        ,
    };
}

pub fn cmakeConfig() []const u8 {
    return
    \\# Relocatable CMake package configuration for ChakraCore SDK
    \\get_filename_component(_CHAKRACORE_PREFIX "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
    \\
    \\set(ChakraCore_VERSION "1.13.0")
    \\set(ChakraCore_INCLUDE_DIRS "${_CHAKRACORE_PREFIX}/include")
    \\set(ChakraCore_NODEAPI_INCLUDE_DIRS "${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi")
    \\set(ChakraCore_LIBRARY_DIRS "${_CHAKRACORE_PREFIX}/lib")
    \\
    \\if(NOT TARGET ChakraCore::ChakraCore)
    \\    if(WIN32)
    \\        if(EXISTS "${_CHAKRACORE_PREFIX}/bin/ChakraCore.dll")
    \\            add_library(ChakraCore::ChakraCore SHARED IMPORTED)
    \\            set_target_properties(ChakraCore::ChakraCore PROPERTIES
    \\                IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/bin/ChakraCore.dll"
    \\                IMPORTED_IMPLIB "${_CHAKRACORE_PREFIX}/lib/ChakraCore.lib"
    \\                INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include"
    \\            )
    \\        else()
    \\            add_library(ChakraCore::ChakraCore STATIC IMPORTED)
    \\            set_target_properties(ChakraCore::ChakraCore PROPERTIES
    \\                IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/lib/ChakraCore.lib"
    \\                INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include"
    \\                INTERFACE_LINK_LIBRARIES "icuuc;icuin;kernel32;user32;ole32;oleaut32;advapi32;uuid;bcrypt;winmm;shlwapi;rpcrt4;version;dbghelp;cabinet;runtimeobject"
    \\            )
    \\        endif()
    \\    elseif(APPLE)
    \\        if(EXISTS "${_CHAKRACORE_PREFIX}/lib/libChakraCore.dylib")
    \\            add_library(ChakraCore::ChakraCore SHARED IMPORTED)
    \\            set_target_properties(ChakraCore::ChakraCore PROPERTIES
    \\                IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/lib/libChakraCore.dylib"
    \\                INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include"
    \\            )
    \\        else()
    \\            add_library(ChakraCore::ChakraCore STATIC IMPORTED)
    \\            set_target_properties(ChakraCore::ChakraCore PROPERTIES
    \\                IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/lib/libChakraCoreStatic.a"
    \\                INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include"
    \\                INTERFACE_LINK_LIBRARIES "-framework CoreFoundation;-framework Security;icuuc;icui18n;icudata;pthread;m"
    \\            )
    \\        endif()
    \\    else()
    \\        if(EXISTS "${_CHAKRACORE_PREFIX}/lib/libChakraCore.so")
    \\            add_library(ChakraCore::ChakraCore SHARED IMPORTED)
    \\            set_target_properties(ChakraCore::ChakraCore PROPERTIES
    \\                IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/lib/libChakraCore.so"
    \\                INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include"
    \\            )
    \\        else()
    \\            add_library(ChakraCore::ChakraCore STATIC IMPORTED)
    \\            set_target_properties(ChakraCore::ChakraCore PROPERTIES
    \\                IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/lib/libChakraCoreStatic.a"
    \\                INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include"
    \\                INTERFACE_LINK_LIBRARIES "icuuc;icui18n;icudata;pthread;dl;m"
    \\            )
    \\        endif()
    \\    endif()
    \\endif()
    \\
    \\if(NOT TARGET ChakraCore::NodeApi)
    \\    if(WIN32 AND EXISTS "${_CHAKRACORE_PREFIX}/bin/libChakraNodeApi.dll")
    \\        add_library(ChakraCore::NodeApi SHARED IMPORTED)
    \\        set_target_properties(ChakraCore::NodeApi PROPERTIES
    \\            IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/bin/libChakraNodeApi.dll"
    \\            IMPORTED_IMPLIB "${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.lib"
    \\            INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi"
    \\            INTERFACE_COMPILE_DEFINITIONS "NAPI_VERSION=10"
    \\            INTERFACE_LINK_LIBRARIES "ChakraCore::ChakraCore"
    \\        )
    \\    elseif(APPLE AND EXISTS "${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.dylib")
    \\        add_library(ChakraCore::NodeApi SHARED IMPORTED)
    \\        set_target_properties(ChakraCore::NodeApi PROPERTIES
    \\            IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.dylib"
    \\            INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi"
    \\            INTERFACE_COMPILE_DEFINITIONS "NAPI_VERSION=10"
    \\            INTERFACE_LINK_LIBRARIES "ChakraCore::ChakraCore"
    \\        )
    \\    elseif(UNIX AND NOT APPLE AND EXISTS "${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.so")
    \\        add_library(ChakraCore::NodeApi SHARED IMPORTED)
    \\        set_target_properties(ChakraCore::NodeApi PROPERTIES
    \\            IMPORTED_LOCATION "${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.so"
    \\            INTERFACE_INCLUDE_DIRECTORIES "${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi"
    \\            INTERFACE_COMPILE_DEFINITIONS "NAPI_VERSION=10"
    \\            INTERFACE_LINK_LIBRARIES "ChakraCore::ChakraCore"
    \\        )
    \\    endif()
    \\endif()
    \\
    \\unset(_CHAKRACORE_PREFIX)
    \\set(ChakraCore_FOUND TRUE)
    \\
    ;
}

pub const GeneratedFiles = struct {
    chakracore_pc: std.Build.LazyPath,
    nodeapi_pc: std.Build.LazyPath,
    cmake_config: std.Build.LazyPath,
};

pub fn addToWriteFiles(wf: *std.Build.Step.WriteFile, platform: Platform) GeneratedFiles {
    return .{
        .chakracore_pc = wf.add("sdk/lib/pkgconfig/chakracore.pc", chakracorePc(platform)),
        .nodeapi_pc = wf.add("sdk/lib/pkgconfig/chakracore-nodeapi.pc", nodeapiPc(platform)),
        .cmake_config = wf.add("sdk/lib/cmake/ChakraCore/ChakraCoreConfig.cmake", cmakeConfig()),
    };
}

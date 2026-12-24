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

pub const WindowsIcuMode = enum {
    icu4c,
    windows,
    none,
};

pub fn chakracorePc(platform: Platform) []const u8 {
    return chakracorePcWithIcu(platform, .icu4c);
}

pub fn chakracorePcWithIcu(platform: Platform, win_icu: WindowsIcuMode) []const u8 {
    return switch (platform) {
        .darwin =>
        "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: ChakraCore\n" ++
            "Description: ChakraCore JavaScript Engine (JsRT C ABI)\n" ++
            "Version: " ++ version ++ "\n" ++
            "Cflags: -I${includedir}\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraCore\n" ++
            "Libs.private: -framework CoreFoundation -framework Security -licuuc -licui18n -licudata -lc++ -lpthread -lm\n",
        .linux =>
        "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: ChakraCore\n" ++
            "Description: ChakraCore JavaScript Engine (JsRT C ABI)\n" ++
            "Version: " ++ version ++ "\n" ++
            "Cflags: -I${includedir}\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraCore\n" ++
            "Libs.private: -licuuc -licui18n -licudata -lpthread -ldl -lm\n",
        .windows => switch (win_icu) {
            .icu4c => "prefix=${pcfiledir}/../..\n" ++
                "exec_prefix=${prefix}\n" ++
                "libdir=${exec_prefix}/lib\n" ++
                "includedir=${prefix}/include\n\n" ++
                "Name: ChakraCore\n" ++
                "Description: ChakraCore JavaScript Engine (JsRT C ABI)\n" ++
                "Version: " ++ version ++ "\n" ++
                "Cflags: -I${includedir}\n" ++
                "Libs: -L${libdir} -lChakraCore\n" ++
                "Libs.private: -licuuc -licuin -lkernel32 -luser32 -lole32 -loleaut32 -ladvapi32 -luuid -lbcrypt -lwinmm -lshlwapi -lrpcrt4 -lversion -ldbghelp -lcabinet -lruntimeobject\n",
            .windows => "prefix=${pcfiledir}/../..\n" ++
                "exec_prefix=${prefix}\n" ++
                "libdir=${exec_prefix}/lib\n" ++
                "includedir=${prefix}/include\n\n" ++
                "Name: ChakraCore\n" ++
                "Description: ChakraCore JavaScript Engine (JsRT C ABI)\n" ++
                "Version: " ++ version ++ "\n" ++
                "Cflags: -I${includedir}\n" ++
                "Libs: -L${libdir} -lChakraCore\n" ++
                "Libs.private: -licu -lkernel32 -luser32 -lole32 -loleaut32 -ladvapi32 -luuid -lbcrypt -lwinmm -lshlwapi -lrpcrt4 -lversion -ldbghelp -lcabinet -lruntimeobject\n",
            .none => "prefix=${pcfiledir}/../..\n" ++
                "exec_prefix=${prefix}\n" ++
                "libdir=${exec_prefix}/lib\n" ++
                "includedir=${prefix}/include\n\n" ++
                "Name: ChakraCore\n" ++
                "Description: ChakraCore JavaScript Engine (JsRT C ABI)\n" ++
                "Version: " ++ version ++ "\n" ++
                "Cflags: -I${includedir}\n" ++
                "Libs: -L${libdir} -lChakraCore\n" ++
                "Libs.private: -lkernel32 -luser32 -lole32 -loleaut32 -ladvapi32 -luuid -lbcrypt -lwinmm -lshlwapi -lrpcrt4 -lversion -ldbghelp -lcabinet -lruntimeobject\n",
        },
    };
}

pub fn nodeapiPc(platform: Platform) []const u8 {
    return switch (platform) {
        .darwin => "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: ChakraCore Node-API\n" ++
            "Description: ChakraCore Node-API v10 Provider and Host Embedding C ABI\n" ++
            "Version: " ++ version ++ "\n" ++
            "Requires: chakracore = " ++ version ++ "\n" ++
            "Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraNodeApi\n" ++
            "Libs.private: -lc++ -lpthread -lm\n",
        .linux => "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: ChakraCore Node-API\n" ++
            "Description: ChakraCore Node-API v10 Provider and Host Embedding C ABI\n" ++
            "Version: " ++ version ++ "\n" ++
            "Requires: chakracore = " ++ version ++ "\n" ++
            "Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lChakraNodeApi\n" ++
            "Libs.private: -lpthread -ldl -lm\n",
        .windows => "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: ChakraCore Node-API\n" ++
            "Description: ChakraCore Node-API v10 Provider and Host Embedding C ABI\n" ++
            "Version: " ++ version ++ "\n" ++
            "Requires: chakracore = " ++ version ++ "\n" ++
            "Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi\n" ++
            "Libs: -L${libdir} -lChakraNodeApi\n" ++
            "Libs.private: -lkernel32\n",
    };
}

pub fn cmakeConfig() []const u8 {
    return cmakeConfigWithIcu(.icu4c);
}

pub fn cmakeConfigWithIcu(win_icu: WindowsIcuMode) []const u8 {
    return switch (win_icu) {
        .icu4c => cmakeConfigComptime("icuuc;icuin;"),
        .windows => cmakeConfigComptime("icu;"),
        .none => cmakeConfigComptime(""),
    };
}

fn cmakeConfigComptime(comptime win_icu_libs: []const u8) []const u8 {
    return "# Relocatable CMake package configuration for ChakraCore SDK\n" ++
        "get_filename_component(_CHAKRACORE_PREFIX \"${CMAKE_CURRENT_LIST_DIR}/../../..\" ABSOLUTE)\n\n" ++
        "set(ChakraCore_VERSION \"" ++ version ++ "\")\n" ++
        "set(ChakraCore_INCLUDE_DIRS \"${_CHAKRACORE_PREFIX}/include\")\n" ++
        "set(ChakraCore_NODEAPI_INCLUDE_DIRS \"${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi\")\n" ++
        "set(ChakraCore_LIBRARY_DIRS \"${_CHAKRACORE_PREFIX}/lib\")\n\n" ++
        "if(NOT TARGET ChakraCore::ChakraCore)\n" ++
        "    if(WIN32)\n" ++
        "        if(EXISTS \"${_CHAKRACORE_PREFIX}/bin/ChakraCore.dll\")\n" ++
        "            add_library(ChakraCore::ChakraCore SHARED IMPORTED)\n" ++
        "            set_target_properties(ChakraCore::ChakraCore PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/bin/ChakraCore.dll\"\n" ++
        "                IMPORTED_IMPLIB \"${_CHAKRACORE_PREFIX}/lib/ChakraCore.lib\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include\"\n" ++
        "            )\n" ++
        "        else()\n" ++
        "            add_library(ChakraCore::ChakraCore STATIC IMPORTED)\n" ++
        "            set_target_properties(ChakraCore::ChakraCore PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/lib/ChakraCore.lib\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include\"\n" ++
        "                INTERFACE_LINK_LIBRARIES \"" ++ win_icu_libs ++ "kernel32;user32;ole32;oleaut32;advapi32;uuid;bcrypt;winmm;shlwapi;rpcrt4;version;dbghelp;cabinet;runtimeobject\"\n" ++
        "            )\n" ++
        "        endif()\n" ++
        "    elseif(APPLE)\n" ++
        "        if(EXISTS \"${_CHAKRACORE_PREFIX}/lib/libChakraCore.dylib\")\n" ++
        "            add_library(ChakraCore::ChakraCore SHARED IMPORTED)\n" ++
        "            set_target_properties(ChakraCore::ChakraCore PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/lib/libChakraCore.dylib\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include\"\n" ++
        "            )\n" ++
        "        else()\n" ++
        "            add_library(ChakraCore::ChakraCore STATIC IMPORTED)\n" ++
        "            set_target_properties(ChakraCore::ChakraCore PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/lib/libChakraCoreStatic.a\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include\"\n" ++
        "                INTERFACE_LINK_LIBRARIES \"-framework CoreFoundation;-framework Security;icuuc;icui18n;icudata;pthread;m\"\n" ++
        "            )\n" ++
        "        endif()\n" ++
        "    else()\n" ++
        "        if(EXISTS \"${_CHAKRACORE_PREFIX}/lib/libChakraCore.so\")\n" ++
        "            add_library(ChakraCore::ChakraCore SHARED IMPORTED)\n" ++
        "            set_target_properties(ChakraCore::ChakraCore PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/lib/libChakraCore.so\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include\"\n" ++
        "            )\n" ++
        "        else()\n" ++
        "            add_library(ChakraCore::ChakraCore STATIC IMPORTED)\n" ++
        "            set_target_properties(ChakraCore::ChakraCore PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/lib/libChakraCoreStatic.a\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include\"\n" ++
        "                INTERFACE_LINK_LIBRARIES \"icuuc;icui18n;icudata;pthread;dl;m\"\n" ++
        "            )\n" ++
        "        endif()\n" ++
        "    endif()\n" ++
        "endif()\n\n" ++
        "if(NOT TARGET ChakraCore::NodeApi)\n" ++
        "    if(WIN32 AND EXISTS \"${_CHAKRACORE_PREFIX}/bin/libChakraNodeApi.dll\")\n" ++
        "        add_library(ChakraCore::NodeApi SHARED IMPORTED)\n" ++
        "        set_target_properties(ChakraCore::NodeApi PROPERTIES\n" ++
        "            IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/bin/libChakraNodeApi.dll\"\n" ++
        "            IMPORTED_IMPLIB \"${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.lib\"\n" ++
        "            INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi\"\n" ++
        "            INTERFACE_COMPILE_DEFINITIONS \"NAPI_VERSION=10\"\n" ++
        "            INTERFACE_LINK_LIBRARIES \"ChakraCore::ChakraCore\"\n" ++
        "        )\n" ++
        "    elseif(APPLE AND EXISTS \"${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.dylib\")\n" ++
        "        add_library(ChakraCore::NodeApi SHARED IMPORTED)\n" ++
        "        set_target_properties(ChakraCore::NodeApi PROPERTIES\n" ++
        "            IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.dylib\"\n" ++
        "            INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi\"\n" ++
        "            INTERFACE_COMPILE_DEFINITIONS \"NAPI_VERSION=10\"\n" ++
        "            INTERFACE_LINK_LIBRARIES \"ChakraCore::ChakraCore\"\n" ++
        "        )\n" ++
        "    elseif(UNIX AND NOT APPLE AND EXISTS \"${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.so\")\n" ++
        "        add_library(ChakraCore::NodeApi SHARED IMPORTED)\n" ++
        "        set_target_properties(ChakraCore::NodeApi PROPERTIES\n" ++
        "            IMPORTED_LOCATION \"${_CHAKRACORE_PREFIX}/lib/libChakraNodeApi.so\"\n" ++
        "            INTERFACE_INCLUDE_DIRECTORIES \"${_CHAKRACORE_PREFIX}/include;${_CHAKRACORE_PREFIX}/include/nodeapi\"\n" ++
        "            INTERFACE_COMPILE_DEFINITIONS \"NAPI_VERSION=10\"\n" ++
        "            INTERFACE_LINK_LIBRARIES \"ChakraCore::ChakraCore\"\n" ++
        "        )\n" ++
        "    endif()\n" ++
        "endif()\n\n" ++
        "unset(_CHAKRACORE_PREFIX)\n" ++
        "set(ChakraCore_FOUND TRUE)\n";
}

pub const GeneratedFiles = struct {
    chakracore_pc: std.Build.LazyPath,
    nodeapi_pc: std.Build.LazyPath,
    cmake_config: std.Build.LazyPath,
};

pub fn addToWriteFiles(wf: *std.Build.Step.WriteFile, platform: Platform) GeneratedFiles {
    return addToWriteFilesWithIcu(wf, platform, .icu4c);
}

pub fn addToWriteFilesWithIcu(wf: *std.Build.Step.WriteFile, platform: Platform, win_icu: WindowsIcuMode) GeneratedFiles {
    return .{
        .chakracore_pc = wf.add("sdk/lib/pkgconfig/chakracore.pc", chakracorePcWithIcu(platform, win_icu)),
        .nodeapi_pc = wf.add("sdk/lib/pkgconfig/chakracore-nodeapi.pc", nodeapiPc(platform)),
        .cmake_config = wf.add("sdk/lib/cmake/ChakraCore/ChakraCoreConfig.cmake", cmakeConfigWithIcu(win_icu)),
    };
}

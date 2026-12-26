//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
//! Relocatable pkg-config (.pc) and CMake (AgniJSConfig.cmake) metadata
//! generators shared by the macOS (build.zig), Linux (tools/build/linux.zig),
//! and Windows (tools/build/windows.zig) build graphs.

const std = @import("std");

pub const version = "0.1.0";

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

pub fn agnijsPc(platform: Platform) []const u8 {
    return agnijsPcWithIcu(platform, .icu4c);
}

pub fn agnijsPcWithIcu(platform: Platform, win_icu: WindowsIcuMode) []const u8 {
    return switch (platform) {
        .darwin =>
        "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: AgniJS\n" ++
            "Description: AgniJS JavaScript Engine (JsRT C ABI)\n" ++
            "Version: " ++ version ++ "\n" ++
            "Cflags: -I${includedir}\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lagnijs\n" ++
            "Libs.private: -framework CoreFoundation -framework Security -licuuc -licui18n -licudata -lc++ -lpthread -lm\n",
        .linux =>
        "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: AgniJS\n" ++
            "Description: AgniJS JavaScript Engine (JsRT C ABI)\n" ++
            "Version: " ++ version ++ "\n" ++
            "Cflags: -I${includedir}\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lagnijs\n" ++
            "Libs.private: -licuuc -licui18n -licudata -lpthread -ldl -lm\n",
        .windows => switch (win_icu) {
            .icu4c => "prefix=${pcfiledir}/../..\n" ++
                "exec_prefix=${prefix}\n" ++
                "libdir=${exec_prefix}/lib\n" ++
                "includedir=${prefix}/include\n\n" ++
                "Name: AgniJS\n" ++
                "Description: AgniJS JavaScript Engine (JsRT C ABI)\n" ++
                "Version: " ++ version ++ "\n" ++
                "Cflags: -I${includedir}\n" ++
                "Libs: -L${libdir} -lagnijs\n" ++
                "Libs.private: -licuuc -licuin -lkernel32 -luser32 -lole32 -loleaut32 -ladvapi32 -luuid -lbcrypt -lwinmm -lshlwapi -lrpcrt4 -lversion -ldbghelp -lcabinet -lruntimeobject\n",
            .windows => "prefix=${pcfiledir}/../..\n" ++
                "exec_prefix=${prefix}\n" ++
                "libdir=${exec_prefix}/lib\n" ++
                "includedir=${prefix}/include\n\n" ++
                "Name: AgniJS\n" ++
                "Description: AgniJS JavaScript Engine (JsRT C ABI)\n" ++
                "Version: " ++ version ++ "\n" ++
                "Cflags: -I${includedir}\n" ++
                "Libs: -L${libdir} -lagnijs\n" ++
                "Libs.private: -licu -lkernel32 -luser32 -lole32 -loleaut32 -ladvapi32 -luuid -lbcrypt -lwinmm -lshlwapi -lrpcrt4 -lversion -ldbghelp -lcabinet -lruntimeobject\n",
            .none => "prefix=${pcfiledir}/../..\n" ++
                "exec_prefix=${prefix}\n" ++
                "libdir=${exec_prefix}/lib\n" ++
                "includedir=${prefix}/include\n\n" ++
                "Name: AgniJS\n" ++
                "Description: AgniJS JavaScript Engine (JsRT C ABI)\n" ++
                "Version: " ++ version ++ "\n" ++
                "Cflags: -I${includedir}\n" ++
                "Libs: -L${libdir} -lagnijs\n" ++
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
            "Name: AgniJS Node-API\n" ++
            "Description: AgniJS Node-API v10 Provider and Host Embedding C ABI\n" ++
            "Version: " ++ version ++ "\n" ++
            "Requires: agnijs = " ++ version ++ "\n" ++
            "Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lagni_nodeapi\n" ++
            "Libs.private: -lc++ -lpthread -lm\n",
        .linux => "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: AgniJS Node-API\n" ++
            "Description: AgniJS Node-API v10 Provider and Host Embedding C ABI\n" ++
            "Version: " ++ version ++ "\n" ++
            "Requires: agnijs = " ++ version ++ "\n" ++
            "Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi\n" ++
            "Libs: -L${libdir} -Wl,-rpath,${libdir} -lagni_nodeapi\n" ++
            "Libs.private: -lpthread -ldl -lm\n",
        .windows => "prefix=${pcfiledir}/../..\n" ++
            "exec_prefix=${prefix}\n" ++
            "libdir=${exec_prefix}/lib\n" ++
            "includedir=${prefix}/include\n\n" ++
            "Name: AgniJS Node-API\n" ++
            "Description: AgniJS Node-API v10 Provider and Host Embedding C ABI\n" ++
            "Version: " ++ version ++ "\n" ++
            "Requires: agnijs = " ++ version ++ "\n" ++
            "Cflags: -DNAPI_VERSION=10 -I${includedir} -I${includedir}/nodeapi\n" ++
            "Libs: -L${libdir} -lagni_nodeapi\n" ++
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
    return "# Relocatable CMake package configuration for AgniJS SDK\n" ++
        "get_filename_component(_AGNIJS_PREFIX \"${CMAKE_CURRENT_LIST_DIR}/../../..\" ABSOLUTE)\n\n" ++
        "set(AgniJS_VERSION \"" ++ version ++ "\")\n" ++
        "set(AgniJS_INCLUDE_DIRS \"${_AGNIJS_PREFIX}/include\")\n" ++
        "set(AgniJS_NODEAPI_INCLUDE_DIRS \"${_AGNIJS_PREFIX}/include;${_AGNIJS_PREFIX}/include/nodeapi\")\n" ++
        "set(AgniJS_LIBRARY_DIRS \"${_AGNIJS_PREFIX}/lib\")\n\n" ++
        "if(NOT TARGET AgniJS::AgniJS)\n" ++
        "    if(WIN32)\n" ++
        "        if(EXISTS \"${_AGNIJS_PREFIX}/bin/agnijs.dll\")\n" ++
        "            add_library(AgniJS::AgniJS SHARED IMPORTED)\n" ++
        "            set_target_properties(AgniJS::AgniJS PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/bin/agnijs.dll\"\n" ++
        "                IMPORTED_IMPLIB \"${_AGNIJS_PREFIX}/lib/agnijs.lib\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include\"\n" ++
        "            )\n" ++
        "        else()\n" ++
        "            add_library(AgniJS::AgniJS STATIC IMPORTED)\n" ++
        "            set_target_properties(AgniJS::AgniJS PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/lib/agnijs_static.lib\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include\"\n" ++
        "                INTERFACE_LINK_LIBRARIES \"" ++ win_icu_libs ++ "kernel32;user32;ole32;oleaut32;advapi32;uuid;bcrypt;winmm;shlwapi;rpcrt4;version;dbghelp;cabinet;runtimeobject\"\n" ++
        "            )\n" ++
        "        endif()\n" ++
        "    elseif(APPLE)\n" ++
        "        if(EXISTS \"${_AGNIJS_PREFIX}/lib/libagnijs.dylib\")\n" ++
        "            add_library(AgniJS::AgniJS SHARED IMPORTED)\n" ++
        "            set_target_properties(AgniJS::AgniJS PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/lib/libagnijs.dylib\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include\"\n" ++
        "            )\n" ++
        "        else()\n" ++
        "            add_library(AgniJS::AgniJS STATIC IMPORTED)\n" ++
        "            set_target_properties(AgniJS::AgniJS PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/lib/libagnijs_static.a\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include\"\n" ++
        "                INTERFACE_LINK_LIBRARIES \"-framework CoreFoundation;-framework Security;icuuc;icui18n;icudata;pthread;m\"\n" ++
        "            )\n" ++
        "        endif()\n" ++
        "    else()\n" ++
        "        if(EXISTS \"${_AGNIJS_PREFIX}/lib/libagnijs.so\")\n" ++
        "            add_library(AgniJS::AgniJS SHARED IMPORTED)\n" ++
        "            set_target_properties(AgniJS::AgniJS PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/lib/libagnijs.so\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include\"\n" ++
        "            )\n" ++
        "        else()\n" ++
        "            add_library(AgniJS::AgniJS STATIC IMPORTED)\n" ++
        "            set_target_properties(AgniJS::AgniJS PROPERTIES\n" ++
        "                IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/lib/libagnijs_static.a\"\n" ++
        "                INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include\"\n" ++
        "                INTERFACE_LINK_LIBRARIES \"icuuc;icui18n;icudata;pthread;dl;m\"\n" ++
        "            )\n" ++
        "        endif()\n" ++
        "    endif()\n" ++
        "endif()\n\n" ++
        "if(NOT TARGET AgniJS::NodeApi)\n" ++
        "    if(WIN32 AND EXISTS \"${_AGNIJS_PREFIX}/bin/libagni_nodeapi.dll\")\n" ++
        "        add_library(AgniJS::NodeApi SHARED IMPORTED)\n" ++
        "        set_target_properties(AgniJS::NodeApi PROPERTIES\n" ++
        "            IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/bin/libagni_nodeapi.dll\"\n" ++
        "            IMPORTED_IMPLIB \"${_AGNIJS_PREFIX}/lib/libagni_nodeapi.lib\"\n" ++
        "            INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include;${_AGNIJS_PREFIX}/include/nodeapi\"\n" ++
        "            INTERFACE_COMPILE_DEFINITIONS \"NAPI_VERSION=10\"\n" ++
        "            INTERFACE_LINK_LIBRARIES \"AgniJS::AgniJS\"\n" ++
        "        )\n" ++
        "    elseif(APPLE AND EXISTS \"${_AGNIJS_PREFIX}/lib/libagni_nodeapi.dylib\")\n" ++
        "        add_library(AgniJS::NodeApi SHARED IMPORTED)\n" ++
        "        set_target_properties(AgniJS::NodeApi PROPERTIES\n" ++
        "            IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/lib/libagni_nodeapi.dylib\"\n" ++
        "            INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include;${_AGNIJS_PREFIX}/include/nodeapi\"\n" ++
        "            INTERFACE_COMPILE_DEFINITIONS \"NAPI_VERSION=10\"\n" ++
        "            INTERFACE_LINK_LIBRARIES \"AgniJS::AgniJS\"\n" ++
        "        )\n" ++
        "    elseif(UNIX AND NOT APPLE AND EXISTS \"${_AGNIJS_PREFIX}/lib/libagni_nodeapi.so\")\n" ++
        "        add_library(AgniJS::NodeApi SHARED IMPORTED)\n" ++
        "        set_target_properties(AgniJS::NodeApi PROPERTIES\n" ++
        "            IMPORTED_LOCATION \"${_AGNIJS_PREFIX}/lib/libagni_nodeapi.so\"\n" ++
        "            INTERFACE_INCLUDE_DIRECTORIES \"${_AGNIJS_PREFIX}/include;${_AGNIJS_PREFIX}/include/nodeapi\"\n" ++
        "            INTERFACE_COMPILE_DEFINITIONS \"NAPI_VERSION=10\"\n" ++
        "            INTERFACE_LINK_LIBRARIES \"AgniJS::AgniJS\"\n" ++
        "        )\n" ++
        "    endif()\n" ++
        "endif()\n\n" ++
        "unset(_AGNIJS_PREFIX)\n" ++
        "set(AgniJS_FOUND TRUE)\n";
}

pub const GeneratedFiles = struct {
    agnijs_pc: std.Build.LazyPath,
    nodeapi_pc: std.Build.LazyPath,
    cmake_config: std.Build.LazyPath,
};

pub fn addToWriteFiles(wf: *std.Build.Step.WriteFile, platform: Platform) GeneratedFiles {
    return addToWriteFilesWithIcu(wf, platform, .icu4c);
}

pub fn addToWriteFilesWithIcu(wf: *std.Build.Step.WriteFile, platform: Platform, win_icu: WindowsIcuMode) GeneratedFiles {
    return .{
        .agnijs_pc = wf.add("sdk/lib/pkgconfig/agnijs.pc", agnijsPcWithIcu(platform, win_icu)),
        .nodeapi_pc = wf.add("sdk/lib/pkgconfig/agnijs-nodeapi.pc", nodeapiPc(platform)),
        .cmake_config = wf.add("sdk/lib/cmake/AgniJS/AgniJSConfig.cmake", cmakeConfigWithIcu(win_icu)),
    };
}

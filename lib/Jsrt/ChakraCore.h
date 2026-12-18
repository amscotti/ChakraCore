//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
/// \mainpage Chakra Hosting API Reference
///
/// Chakra is Microsoft's JavaScript engine. It is an integral part of Internet Explorer but can
/// also be hosted independently by other applications. This reference describes the APIs available
/// to applications to host Chakra.
///

/// \file
/// \brief The Chakra Core hosting API.
///
/// This file contains a flat C API layer. This is the API exported by ChakraCore.dll.

#ifdef _MSC_VER
#pragma once
#endif // _MSC_VER

#ifndef _CHAKRACORE_H_
#define _CHAKRACORE_H_

#if !defined(NTBUILD) && !defined(_CHAKRACOREBUILD)
#define _CHAKRACOREBUILD
#endif

#include "ChakraCommon.h"
#include "ChakraDebug.h"

// Begin ChakraCore only APIs
#ifdef _CHAKRACOREBUILD

/// <summary>
///     A reference to an ES module.
/// </summary>
/// <remarks>
///     A module record represents an ES module.
/// </remarks>
typedef void* JsModuleRecord;

/// <summary>
///     A reference to an object owned by the SharedArrayBuffer.
/// </summary>
/// <remarks>
///     This represents SharedContents which is heap allocated object, it can be passed through
///     different runtimes to share the underlying buffer.
/// </remarks>
typedef void *JsSharedArrayBufferContentHandle;

/// <summary>
///     A reference to a SCA Serializer.
/// </summary>
/// <remarks>
///     This represents the internal state of a Serializer
/// </remarks>
typedef void *JsVarSerializerHandle;

/// <summary>
///     A reference to a SCA Deserializer.
/// </summary>
/// <remarks>
///     This represents the internal state of a Deserializer
/// </remarks>
typedef void *JsVarDeserializerHandle;


/// <summary>
///     Flags for parsing a module.
/// </summary>
typedef enum JsParseModuleSourceFlags
{
    /// <summary>
    ///     Module source is UTF16.
    /// </summary>
    JsParseModuleSourceFlags_DataIsUTF16LE = 0x00000000,
    /// <summary>
    ///     Module source is UTF8.
    /// </summary>
    JsParseModuleSourceFlags_DataIsUTF8 = 0x00000001
} JsParseModuleSourceFlags;

/// <summary>
///     The types of host info that can be set on a module record with JsSetModuleHostInfo.
/// </summary>
/// <remarks>
///     For more information see JsSetModuleHostInfo.
/// </remarks>
typedef enum JsModuleHostInfoKind
{
    /// <summary>
    ///     An exception object - e.g. if the module file cannot be found.
    /// </summary>
    JsModuleHostInfo_Exception = 0x01,
    /// <summary>
    ///     Host defined info.
    /// </summary>
    JsModuleHostInfo_HostDefined = 0x02,
    /// <summary>
    ///     Callback for receiving notification when module is ready.
    /// </summary>
    JsModuleHostInfo_NotifyModuleReadyCallback = 0x3,
    /// <summary>
    ///     Callback for receiving notification to fetch a dependent module.
    /// </summary>
    JsModuleHostInfo_FetchImportedModuleCallback = 0x4,
    /// <summary>
    ///     Callback for receiving notification for calls to ```import()```
    /// </summary>
    JsModuleHostInfo_FetchImportedModuleFromScriptCallback = 0x5,
    /// <summary>
    ///     URL for use in error stack traces and debugging.
    /// </summary>
    JsModuleHostInfo_Url = 0x6,
    /// <summary>
    ///     Callback to allow host to initialize import.meta object properties.
    /// </summary>
    JsModuleHostInfo_InitializeImportMetaCallback = 0x7,
    /// <summary>
    ///     Callback to report module completion or exception thrown when evaluating a module.
    /// </summary>
    JsModuleHostInfo_ReportModuleCompletionCallback = 0x8,
    /// <summary>
    ///     Callback for receiving notification to fetch a dependent module,
    ///     with its import attributes (ES2025). When set, the engine routes
    ///     every static-import fetch through this callback; requests without
    ///     attributes arrive with the <c>attributes</c> parameter set to
    ///     the <c>undefined</c> value.
    /// </summary>
    JsModuleHostInfo_FetchImportedModuleWithAttributesCallback = 0x9,
    /// <summary>
    ///     Callback for receiving notification to fetch imported modules
    ///     dynamically in scripts, with the import() options attributes
    ///     (ES2025). When set, the engine routes every dynamic-import fetch
    ///     through this callback; requests without attributes arrive with
    ///     the <c>attributes</c> parameter set to the <c>undefined</c> value.
    /// </summary>
    JsModuleHostInfo_FetchImportedModuleFromScriptWithAttributesCallback = 0xA
} JsModuleHostInfoKind;

/// <summary>
///     The possible states for a Promise object.
/// </summary>
typedef enum _JsPromiseState
{
    JsPromiseStatePending = 0x0,
    JsPromiseStateFulfilled = 0x1,
    JsPromiseStateRejected = 0x2
} JsPromiseState;

/// <summary>
///     The lifecycle event types delivered to a <c>JsPromiseHookCallback</c>.
/// </summary>
typedef enum _JsPromiseHookType
{
    JsPromiseHookInit = 0,
    JsPromiseHookBefore = 1,
    JsPromiseHookAfter = 2,
    JsPromiseHookResolve = 3
} JsPromiseHookType;

/// <summary>
///     User implemented callback to fetch additional imported modules in ES modules.
/// </summary>
/// <remarks>
///     The callback is invoked on the current runtime execution thread, therefore execution is blocked until 
///     the callback completes. Notify the host to fetch the dependent module. This is the "import" part 
///     before HostResolveImportedModule in ES6 spec. This notifies the host that the referencing module has
///     the specified module dependency, and the host needs to retrieve the module back.
///
///     Callback should:
///     1. Check if the requested module has been requested before - if yes return the existing
///         module record
///     2. If no create and initialize a new module record with JsInitializeModuleRecord to
///         return and schedule a call to JsParseModuleSource for the new record.
/// </remarks>
/// <param name="referencingModule">The referencing module that is requesting the dependent module.</param>
/// <param name="specifier">The specifier coming from the module source code.</param>
/// <param name="dependentModuleRecord">The ModuleRecord of the dependent module. If the module was requested 
///                                     before from other source, return the existing ModuleRecord, otherwise
///                                     return a newly created ModuleRecord.</param>
/// <returns>
///     Returns a <c>JsNoError</c> if the operation succeeded an error code otherwise.
/// </returns>
typedef JsErrorCode(CHAKRA_CALLBACK * FetchImportedModuleCallBack)(_In_ JsModuleRecord referencingModule, _In_ JsValueRef specifier, _Outptr_result_maybenull_ JsModuleRecord* dependentModuleRecord);

/// <summary>
///     User implemented callback to fetch imported modules dynamically in scripts.
/// </summary>
/// <remarks>
///     The callback is invoked on the current runtime execution thread, therefore execution is blocked until
///     the callback completes. Notify the host to fetch the dependent module. This is used for the dynamic
///     import() syntax.
///
///     Callback should:
///     1. Check if the requested module has been requested before - if yes return the existing module record
///     2. If no create and initialize a new module record with JsInitializeModuleRecord to return and
///         schedule a call to JsParseModuleSource for the new record.
/// </remarks>
/// <param name="dwReferencingSourceContext">The referencing script context that calls import()</param>
/// <param name="specifier">The specifier provided to the import() call.</param>
/// <param name="dependentModuleRecord">The ModuleRecord of the dependent module. If the module was requested
///                                     before from other source, return the existing ModuleRecord, otherwise
///                                     return a newly created ModuleRecord.</param>
/// <returns>
///     Returns <c>JsNoError</c> if the operation succeeded or an error code otherwise.
/// </returns>
typedef JsErrorCode(CHAKRA_CALLBACK * FetchImportedModuleFromScriptCallBack)(_In_ JsSourceContext dwReferencingSourceContext, _In_ JsValueRef specifier, _Outptr_result_maybenull_ JsModuleRecord* dependentModuleRecord);

/// <summary>
///     User implemented callback to fetch additional imported modules in ES modules, with import attributes.
/// </summary>
/// <remarks>
///     This is the attributes-capable form of <c>FetchImportedModuleCallBack</c>, added for
///     ES2025 import attributes. When a host registers this callback (via
///     <c>JsModuleHostInfo_FetchImportedModuleWithAttributesCallback</c>), the
///     engine routes every static-import fetch through it: requests carrying
///     attributes pass an engine-created object whose own enumerable string
///     properties map attribute names to attribute values (both strings,
///     in sorted key order); requests without attributes pass
///     <c>undefined</c>. When this callback is not registered, requests
///     without attributes fall back to <c>FetchImportedModuleCallBack</c>
///     unchanged, while requests carrying attributes fail to load.
/// </remarks>
/// <param name="referencingModule">The referencing module that is requesting the dependent module.</param>
/// <param name="specifier">The specifier coming from the module source code.</param>
/// <param name="attributes">The import attributes object, or <c>undefined</c> when the request has none.</param>
/// <param name="dependentModuleRecord">The ModuleRecord of the dependent module. If the module was requested
///                                     before from other source, return the existing ModuleRecord, otherwise
///                                     return a newly created ModuleRecord.</param>
/// <returns>
///     Returns a <c>JsNoError</c> if the operation succeeded an error code otherwise.
/// </returns>
typedef JsErrorCode(CHAKRA_CALLBACK * FetchImportedModuleWithAttributesCallBack)(_In_ JsModuleRecord referencingModule, _In_ JsValueRef specifier, _In_ JsValueRef attributes, _Outptr_result_maybenull_ JsModuleRecord* dependentModuleRecord);

/// <summary>
///     User implemented callback to fetch imported modules dynamically in scripts, with import attributes.
/// </summary>
/// <remarks>
///     This is the attributes-capable form of
///     <c>FetchImportedModuleFromScriptCallBack</c>, added for ES2025
///     <c>import()</c> options. When a host registers this callback (via
///     <c>JsModuleHostInfo_FetchImportedModuleFromScriptWithAttributesCallback</c>),
///     the engine routes every dynamic-import fetch through it: the second
///     <c>import()</c> argument's validated "with" attributes arrive as an
///     engine-created object (own enumerable string properties mapping names
///     to string values); requests without attributes pass <c>undefined</c>.
///     When this callback is not registered, requests without attributes fall
///     back to <c>FetchImportedModuleFromScriptCallBack</c> unchanged, while
///     requests carrying attributes fail to load.
/// </remarks>
/// <param name="dwReferencingSourceContext">The referencing script context that calls import()</param>
/// <param name="specifier">The specifier provided to the import() call.</param>
/// <param name="attributes">The import attributes object, or <c>undefined</c> when the request has none.</param>
/// <param name="dependentModuleRecord">The ModuleRecord of the dependent module. If the module was requested
///                                     before from other source, return the existing ModuleRecord, otherwise
///                                     return a newly created ModuleRecord.</param>
/// <returns>
///     Returns <c>JsNoError</c> if the operation succeeded or an error code otherwise.
/// </returns>
typedef JsErrorCode(CHAKRA_CALLBACK * FetchImportedModuleFromScriptWithAttributesCallBack)(_In_ JsSourceContext dwReferencingSourceContext, _In_ JsValueRef specifier, _In_ JsValueRef attributes, _Outptr_result_maybenull_ JsModuleRecord* dependentModuleRecord);

/// <summary>
///     User implemented callback to get notification when the module is ready.
/// </summary>
/// <remarks>
///     The callback is invoked on the current runtime execution thread, therefore execution is blocked until the
///     callback completes. This callback should schedule a call to JsEvaluateModule to run the module that has been loaded.
/// </remarks>
/// <param name="referencingModule">The referencing module that has finished running ModuleDeclarationInstantiation step.</param>
/// <param name="exceptionVar">If nullptr, the module is successfully initialized and host should queue the execution job
///                            otherwise it's the exception object.</param>
/// <returns>
///     Returns a JsErrorCode - note, the return value is ignored.
/// </returns>
typedef JsErrorCode(CHAKRA_CALLBACK * NotifyModuleReadyCallback)(_In_opt_ JsModuleRecord referencingModule, _In_opt_ JsValueRef exceptionVar);

/// <summary>
///     User implemented callback to fill in module properties for the import.meta object.
/// </summary>
/// <remarks>
///     This callback allows the host to fill module details for the referencing module in the import.meta object
///     loaded by script.
///     The callback is invoked on the current runtime execution thread, therefore execution is blocked until the
///     callback completes.
/// </remarks>
/// <param name="referencingModule">The referencing module that is loading an import.meta object.</param>
/// <param name="importMetaVar">The object which will be returned to script for the referencing module.</param>
/// <returns>
///     Returns a JsErrorCode - note, the return value is ignored.
/// </returns>
typedef JsErrorCode(CHAKRA_CALLBACK * InitializeImportMetaCallback)(_In_opt_ JsModuleRecord referencingModule, _In_opt_ JsValueRef importMetaVar);

/// <summary>
///     User implemented callback to report completion of module execution.
/// </summary>
/// <remarks>
///     This callback is used to report the completion of module execution and to report any runtime exceptions.
///     Note it is not used for dynamicly imported modules import() as the reuslt from those are handled with a
///     promise.
///     If this callback is not set and a module produces an exception:
///     a) a purely synchronous module tree with an exception will set the exception on the runtime
///        (this is not done if this callback is set)
///     b) an exception in an asynchronous module tree will not be reported directly.
///
///     However in all cases the exception will be set on the JsModuleRecord.
/// </remarks>
/// <param name="module">The root module that has completed either with an exception or normally.</param>
/// <param name="exception">The exception object which was thrown or nullptr if the module had a normal completion.</param>
/// <returns>
///     Returns a JsErrorCode: JsNoError if successful.
/// </returns>
typedef JsErrorCode(CHAKRA_CALLBACK * ReportModuleCompletionCallback)(_In_ JsModuleRecord module, _In_opt_ JsValueRef exception);

/// <summary>
///     A structure containing information about a native function callback.
/// </summary>
typedef struct JsNativeFunctionInfo
{
    JsValueRef thisArg;
    JsValueRef newTargetArg;
    bool isConstructCall;
}JsNativeFunctionInfo;

/// <summary>
///     A function callback.
/// </summary>
/// <param name="callee">
///     A function object that represents the function being invoked.
/// </param>
/// <param name="arguments">The arguments to the call.</param>
/// <param name="argumentCount">The number of arguments.</param>
/// <param name="info">Additional information about this function call.</param>
/// <param name="callbackState">
///     The state passed to <c>JsCreateFunction</c>.
/// </param>
/// <returns>The result of the call, if any.</returns>
typedef _Ret_maybenull_ JsValueRef(CHAKRA_CALLBACK * JsEnhancedNativeFunction)(_In_ JsValueRef callee, _In_ JsValueRef *arguments, _In_ unsigned short argumentCount, _In_ JsNativeFunctionInfo *info, _In_opt_ void *callbackState);

/// <summary>
///     A Promise Rejection Tracker callback.
/// </summary>
/// <remarks>
///     The host can specify a promise rejection tracker callback in <c>JsSetHostPromiseRejectionTracker</c>.
///     If a promise is rejected with no reactions or a reaction is added to a promise that was rejected
///     before it had reactions by default nothing is done.
///     A Promise Rejection Tracker callback may be set - which will then be called when this occurs.
///     Note - per draft ECMASpec 2018 25.4.1.9 this function should not set or return an exception
///     Note also the promise and reason parameters may be garbage collected after this function is called
///     if you wish to make further use of them you will need to use JsAddRef to preserve them
///     However if you use JsAddRef you must also call JsRelease and not hold unto them after 
///     a handled notification (both per spec and to avoid memory leaks)
/// </remarks>
/// <param name="promise">The promise object, represented as a JsValueRef.</param>
/// <param name="reason">The value/cause of the rejection, represented as a JsValueRef.</param>
/// <param name="handled">Boolean - false for promiseRejected: i.e. if the promise has just been rejected with no handler, 
///                         true for promiseHandled: i.e. if it was rejected before without a handler and is now being handled.</param>
/// <param name="callbackState">The state passed to <c>JsSetHostPromiseRejectionTracker</c>.</param>
typedef void (CHAKRA_CALLBACK *JsHostPromiseRejectionTrackerCallback)(_In_ JsValueRef promise, _In_ JsValueRef reason, _In_ bool handled, _In_opt_ void *callbackState);

/// <summary>
///     A Promise lifecycle hook callback.
/// </summary>
/// <remarks>
///     The host can specify a promise hook callback in <c>JsSetPromiseHook</c>.
///     The callback is invoked synchronously on the runtime thread for Promise lifecycle
///     events: <c>JsPromiseHookInit</c> (with <c>parentPromise</c> set when chained via
///     <c>then</c>/<c>await</c>), <c>JsPromiseHookBefore</c> and <c>JsPromiseHookAfter</c>
///     paired around reaction execution, and <c>JsPromiseHookResolve</c> on first settlement.
/// </remarks>
/// <param name="type">The Promise lifecycle event type.</param>
/// <param name="promise">The Promise associated with this lifecycle event.</param>
/// <param name="parentPromise">
///     For <c>JsPromiseHookInit</c>, the parent Promise if chained, or <c>NULL</c>.
///     <c>NULL</c> for all other event types.
/// </param>
/// <param name="callbackState">The state passed to <c>JsSetPromiseHook</c>.</param>
typedef void (CHAKRA_CALLBACK *JsPromiseHookCallback)(
    _In_ JsPromiseHookType type,
    _In_ JsValueRef promise,
    _In_opt_ JsValueRef parentPromise,
    _In_opt_ void *callbackState);

/// <summary>
///     A structure containing information about interceptors.
/// </summary>
typedef struct _JsGetterSetterInterceptor {
    JsValueRef getTrap;
    JsValueRef setTrap;
    JsValueRef deletePropertyTrap;
    JsValueRef enumerateTrap;
    JsValueRef ownKeysTrap;
    JsValueRef hasTrap;
    JsValueRef getOwnPropertyDescriptorTrap;
    JsValueRef definePropertyTrap;
    JsValueRef initializerTrap;
} JsGetterSetterInterceptor;

/// <summary>
///     A callback for tracing references back from Chakra to DOM wrappers.
/// </summary>
typedef void (CHAKRA_CALLBACK *JsDOMWrapperTracingCallback)(_In_opt_ void *data);

/// <summary>
///     A callback for checking whether tracing from Chakra to DOM wrappers has completed.
/// </summary>
typedef bool (CHAKRA_CALLBACK *JsDOMWrapperTracingDoneCallback)(_In_opt_ void *data);

/// <summary>
///     A callback for entering final pause for tracing DOM wrappers.
/// </summary>
typedef void(CHAKRA_CALLBACK *JsDOMWrapperTracingEnterFinalPauseCallback)(_In_opt_ void *data);

/// <summary>
///     A trace callback.
/// </summary>
/// <param name="data">
///     The external data that was passed in when creating the object being traced.
/// </param>
typedef void (CHAKRA_CALLBACK *JsTraceCallback)(_In_opt_ void *data);

/// <summary>
///     Creates a new enhanced JavaScript function.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="nativeFunction">The method to call when the function is invoked.</param>
/// <param name="metadata">If this is not <c>JS_INVALID_REFERENCE</c>, it is converted to a string and used as the name of the function.</param>
/// <param name="callbackState">
///     User provided state that will be passed back to the callback.
/// </param>
/// <param name="function">The new function object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateEnhancedFunction(
    _In_ JsEnhancedNativeFunction nativeFunction,
    _In_opt_ JsValueRef metadata,
    _In_opt_ void *callbackState,
    _Out_ JsValueRef *function);

/// <summary>
///     Initialize a ModuleRecord from host
/// </summary>
/// <remarks>
///     Bootstrap the module loading process by creating a new module record.
/// </remarks>
/// <param name="referencingModule">Unused parameter - exists for backwards compatability, supply nullptr</param>
/// <param name="normalizedSpecifier">The normalized specifier or url for the module - used in script errors, optional.</param>
/// <param name="moduleRecord">The new module record.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsInitializeModuleRecord(
    _In_opt_ JsModuleRecord referencingModule,
    _In_opt_ JsValueRef normalizedSpecifier,
    _Outptr_result_maybenull_ JsModuleRecord* moduleRecord);

/// <summary>
///     Parse the source for an ES module
/// </summary>
/// <remarks>
///     This is basically ParseModule operation in ES6 spec. It is slightly different in that:
///     a) The ModuleRecord was initialized earlier, and passed in as an argument.
///     b) This includes a check to see if the module being Parsed is the last module in the
/// dependency tree. If it is it automatically triggers Module Instantiation.
/// </remarks>
/// <param name="requestModule">The ModuleRecord being parsed.</param>
/// <param name="sourceContext">A cookie identifying the script that can be used by debuggable script contexts.</param>
/// <param name="script">The source script to be parsed, but not executed in this code.</param>
/// <param name="scriptLength">The length of sourceText in bytes. As the input might contain a embedded null.</param>
/// <param name="sourceFlag">The type of the source code passed in. It could be utf16 or utf8 at this time.</param>
/// <param name="exceptionValueRef">The error object if there is parse error.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsParseModuleSource(
    _In_ JsModuleRecord requestModule,
    _In_ JsSourceContext sourceContext,
    _In_ BYTE* script,
    _In_ unsigned int scriptLength,
    _In_ JsParseModuleSourceFlags sourceFlag,
    _Outptr_result_maybenull_ JsValueRef* exceptionValueRef);

/// <summary>
///     Parses the source code of a module with host line and column offsets.
/// </summary>
/// <remarks>
///     Behaves identically to <c>JsParseModuleSource</c>, shifting reported line numbers
///     by <c>lineOffset</c> and first-line column numbers by <c>columnOffset</c> on both
///     compile-error metadata and runtime Error stack traces.
/// </remarks>
/// <param name="requestModule">The ModuleRecord being parsed.</param>
/// <param name="sourceContext">A cookie identifying the script that can be used by debuggable script contexts.</param>
/// <param name="script">The source script to be parsed, but not executed in this code.</param>
/// <param name="scriptLength">The length of sourceText in bytes. As the input might contain a embedded null.</param>
/// <param name="sourceFlag">The type of the source code passed in. It could be utf16 or utf8 at this time.</param>
/// <param name="lineOffset">0-based line offset in the host document.</param>
/// <param name="columnOffset">0-based column offset on the first line in the host document.</param>
/// <param name="exceptionValueRef">The error object if there is parse error.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsParseModuleSourceWithOffsets(
    _In_ JsModuleRecord requestModule,
    _In_ JsSourceContext sourceContext,
    _In_ BYTE* script,
    _In_ unsigned int scriptLength,
    _In_ JsParseModuleSourceFlags sourceFlag,
    _In_ unsigned int lineOffset,
    _In_ unsigned int columnOffset,
    _Outptr_result_maybenull_ JsValueRef* exceptionValueRef);

/// <summary>
///     Execute module code.
/// </summary>
/// <remarks>
///     This method implements 15.2.1.1.6.5, "ModuleEvaluation" concrete method.
///     This method should be called after the engine notifies the host that the module is ready.
///     This method only needs to be called on root modules - it will execute all of the dependent modules.
///
///     One moduleRecord will be executed only once. Additional execution call on the same moduleRecord will fail.
/// </remarks>
/// <param name="requestModule">The ModuleRecord being executed.</param>
/// <param name="result">The return value of the module.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsModuleEvaluation(
    _In_ JsModuleRecord requestModule,
    _Outptr_result_maybenull_ JsValueRef* result);

/// <summary>
///     Set host info for the specified module.
/// </summary>
/// <remarks>
///     This is used for four things:
///     1. Setting up the callbacks for module loading - note these are actually
///         set on the module's Context not the module itself so only have to be set
///         for the first root module in any given context.
///         Alternatively you can set these on the currentContext by supplying a nullptr
///         as the requestModule
///     2. Setting host defined info on a module record - can be anything that
///         you wish to associate with your modules.
///     3. Setting a URL for a module to be used for stack traces/debugging -
///         note this must be set before calling JsParseModuleSource on the module
///         or it will be ignored.
///     4. Setting an exception on the module object - only relevant prior to it being Parsed.
/// </remarks>
/// <param name="requestModule">The request module, optional for setting callbacks, required for other uses.</param>
/// <param name="moduleHostInfo">The type of host info to be set.</param>
/// <param name="hostInfo">The host info to be set.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsSetModuleHostInfo(
    _In_opt_ JsModuleRecord requestModule,
    _In_ JsModuleHostInfoKind moduleHostInfo,
    _In_ void* hostInfo);

/// <summary>
///     Retrieve the host info for the specified module.
/// </summary>
/// <remarks>
///     This can used to retrieve info previously set with JsSetModuleHostInfo.
/// </remarks>
/// <param name="requestModule">The request module.</param>
/// <param name="moduleHostInfo">The type of host info to be retrieved.</param>
/// <param name="hostInfo">The retrieved host info for the module.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetModuleHostInfo(
    _In_  JsModuleRecord requestModule,
    _In_ JsModuleHostInfoKind moduleHostInfo,
    _Outptr_result_maybenull_ void** hostInfo);

/// <summary>
///     Returns metadata relating to the exception that caused the runtime of the current context
///     to be in the exception state and resets the exception state for that runtime. The metadata
///     includes a reference to the exception itself.
/// </summary>
/// <remarks>
///     <para>
///     If the runtime of the current context is not in an exception state, this API will return
///     <c>JsErrorInvalidArgument</c>. If the runtime is disabled, this will return an exception
///     indicating that the script was terminated, but it will not clear the exception (the
///     exception will be cleared if the runtime is re-enabled using
///     <c>JsEnableRuntimeExecution</c>).
///     </para>
///     <para>
///     The metadata value is a javascript object with the following properties: <c>exception</c>, the
///     thrown exception object; <c>line</c>, the 0 indexed line number where the exception was thrown;
///     <c>column</c>, the 0 indexed column number where the exception was thrown; <c>length</c>, the
///     source-length of the cause of the exception; <c>source</c>, a string containing the line of
///     source code where the exception was thrown; and <c>url</c>, a string containing the name of
///     the script file containing the code that threw the exception.
///     </para>
///     <para>
///     Requires an active script context.
///     </para>
/// </remarks>
/// <param name="metadata">The exception metadata for the runtime of the current context.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetAndClearExceptionWithMetadata(
    _Out_ JsValueRef *metadata);

/// <summary>
///     Called by the runtime to load the source code of the serialized script.
/// </summary>
/// <param name="sourceContext">The context passed to Js[Parse|Run]SerializedScriptCallback</param>
/// <param name="script">The script returned.</param>
/// <returns>
///     true if the operation succeeded, false otherwise.
/// </returns>
typedef bool (CHAKRA_CALLBACK * JsSerializedLoadScriptCallback)
    (JsSourceContext sourceContext, _Out_ JsValueRef *value,
    _Out_ JsParseScriptAttributes *parseAttributes);

/// <summary>
///     Create JavascriptString variable from ASCII or Utf8 string
/// </summary>
/// <remarks>
///     <para>
///        Requires an active script context.
///     </para>
///     <para>
///         Input string can be either ASCII or Utf8
///     </para>
/// </remarks>
/// <param name="content">Pointer to string memory.</param>
/// <param name="length">Number of bytes within the string</param>
/// <param name="value">JsValueRef representing the JavascriptString</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCreateString(
        _In_ const char *content,
        _In_ size_t length,
        _Out_ JsValueRef *value);

/// <summary>
///     Create JavascriptString variable from Utf16 string
/// </summary>
/// <remarks>
///     <para>
///         Requires an active script context.
///     </para>
///     <para>
///         Expects Utf16 string
///     </para>
/// </remarks>
/// <param name="content">Pointer to string memory.</param>
/// <param name="length">Number of characters within the string</param>
/// <param name="value">JsValueRef representing the JavascriptString</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCreateStringUtf16(
        _In_ const uint16_t *content,
        _In_ size_t length,
        _Out_ JsValueRef *value);

/// <summary>
///     Write JavascriptString value into C string buffer (Utf8)
/// </summary>
/// <remarks>
///     <para>
///         When size of the `buffer` is unknown,
///         `buffer` argument can be nullptr.
///         In that case, `length` argument will return the length needed.
///     </para>
/// </remarks>
/// <param name="value">JavascriptString value</param>
/// <param name="buffer">Pointer to buffer</param>
/// <param name="bufferSize">Buffer size</param>
/// <param name="length">Total number of characters needed or written</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCopyString(
        _In_ JsValueRef value,
        _Out_opt_ char* buffer,
        _In_ size_t bufferSize,
        _Out_opt_ size_t* length);

/// <summary>
///     Write string value into Utf16 string buffer
/// </summary>
/// <remarks>
///     <para>
///         When size of the `buffer` is unknown,
///         `buffer` argument can be nullptr.
///         In that case, `written` argument will return the length needed.
///     </para>
///     <para>
///         when start is out of range or &lt; 0, returns JsErrorInvalidArgument
///         and `written` will be equal to 0.
///         If calculated length is 0 (It can be due to string length or `start`
///         and length combination), then `written` will be equal to 0 and call
///         returns JsNoError
///     </para>
/// </remarks>
/// <param name="value">JavascriptString value</param>
/// <param name="start">start offset of buffer</param>
/// <param name="length">length to be written</param>
/// <param name="buffer">Pointer to buffer</param>
/// <param name="written">Total number of characters written</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCopyStringUtf16(
        _In_ JsValueRef value,
        _In_ int start,
        _In_ int length,
        _Out_opt_ uint16_t* buffer,
        _Out_opt_ size_t* written);

/// <summary>
///     Parses a script and returns a function representing the script.
/// </summary>
/// <remarks>
///     <para>
///         Requires an active script context.
///     </para>
///     <para>
///         Script source can be either JavascriptString or JavascriptExternalArrayBuffer.
///         In case it is an ExternalArrayBuffer, and the encoding of the buffer is Utf16,
///         JsParseScriptAttributeArrayBufferIsUtf16Encoded is expected on parseAttributes.
///     </para>
///     <para>
///         Use JavascriptExternalArrayBuffer with Utf8/ASCII script source
///         for better performance and smaller memory footprint.
///     </para>
/// </remarks>
/// <param name="script">The script to run.</param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
/// </param>
/// <param name="sourceUrl">The location the script came from.</param>
/// <param name="parseAttributes">Attribute mask for parsing the script</param>
/// <param name="result">The result of the compiled script.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsParse(
        _In_ JsValueRef script,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _In_ JsParseScriptAttributes parseAttributes,
        _Out_ JsValueRef *result);

/// <summary>
///     Executes a script.
/// </summary>
/// <remarks>
///     <para>
///         Requires an active script context.
///     </para>
///     <para>
///         Script source can be either JavascriptString or JavascriptExternalArrayBuffer.
///         In case it is an ExternalArrayBuffer, and the encoding of the buffer is Utf16,
///         JsParseScriptAttributeArrayBufferIsUtf16Encoded is expected on parseAttributes.
///     </para>
///     <para>
///         Use JavascriptExternalArrayBuffer with Utf8/ASCII script source
///         for better performance and smaller memory footprint.
///     </para>
/// </remarks>
/// <param name="script">The script to run.</param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
/// </param>
/// <param name="sourceUrl">The location the script came from</param>
/// <param name="parseAttributes">Attribute mask for parsing the script</param>
/// <param name="result">The result of the script, if any. This parameter can be null.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsRun(
        _In_ JsValueRef script,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _In_ JsParseScriptAttributes parseAttributes,
        _Out_ JsValueRef *result);

/// <summary>
///     Parses a script with host line and column offsets and returns a function representing the script.
/// </summary>
/// <remarks>
///     Behaves identically to <c>JsParse</c>, shifting reported line numbers by <c>lineOffset</c>
///     and first-line column numbers by <c>columnOffset</c> on both compile-error metadata
///     and runtime Error stack traces. Requires an active script context.
/// </remarks>
/// <param name="script">The script to parse.</param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
/// </param>
/// <param name="sourceUrl">The location the script came from.</param>
/// <param name="parseAttributes">Attribute mask for parsing the script</param>
/// <param name="lineOffset">0-based line offset in the host document.</param>
/// <param name="columnOffset">0-based column offset on the first line in the host document.</param>
/// <param name="result">The result of the compiled script.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsParseWithOffsets(
        _In_ JsValueRef script,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _In_ JsParseScriptAttributes parseAttributes,
        _In_ unsigned int lineOffset,
        _In_ unsigned int columnOffset,
        _Out_ JsValueRef *result);

/// <summary>
///     Executes a script with host line and column offsets.
/// </summary>
/// <remarks>
///     Behaves identically to <c>JsRun</c>, shifting reported line numbers by <c>lineOffset</c>
///     and first-line column numbers by <c>columnOffset</c> on both compile-error metadata
///     and runtime Error stack traces. Requires an active script context.
/// </remarks>
/// <param name="script">The script to run.</param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
/// </param>
/// <param name="sourceUrl">The location the script came from.</param>
/// <param name="parseAttributes">Attribute mask for parsing the script</param>
/// <param name="lineOffset">0-based line offset in the host document.</param>
/// <param name="columnOffset">0-based column offset on the first line in the host document.</param>
/// <param name="result">The result of the script, if any. This parameter can be null.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsRunWithOffsets(
        _In_ JsValueRef script,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _In_ JsParseScriptAttributes parseAttributes,
        _In_ unsigned int lineOffset,
        _In_ unsigned int columnOffset,
        _Out_ JsValueRef *result);

/// <summary>
///     Creates the property ID associated with the name.
/// </summary>
/// <remarks>
///     <para>
///         Property IDs are specific to a context and cannot be used across contexts.
///     </para>
///     <para>
///         Requires an active script context.
///     </para>
/// </remarks>
/// <param name="name">
///     The name of the property ID to get or create. The string is expected to be ASCII / utf8 encoded.
///     The name can be any JavaScript property identifier, including all digits.
/// </param>
/// <param name="length">length of the name in bytes</param>
/// <param name="propertyId">The property ID in this runtime for the given name.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCreatePropertyId(
        _In_z_ const char *name,
        _In_ size_t length,
        _Out_ JsPropertyIdRef *propertyId);

/// <summary>
///     Creates the property ID associated with the name.
/// </summary>
/// <remarks>
///     <para>
///         Property IDs are specific to a context and cannot be used across contexts.
///     </para>
///     <para>
///         Requires an active script context.
///     </para>
/// </remarks>
/// <param name="name">
///     The name of the property ID to get or create. The name may consist of only digits.
///     The string is expected to be ASCII / utf8 encoded.
/// </param>
/// <param name="length">length of the name in bytes</param>
/// <param name="propertyString">The property string in this runtime for the given name.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreatePropertyString(
    _In_z_ const char *name,
    _In_ size_t length,
    _Out_ JsValueRef* propertyString);

/// <summary>
///     Copies the name associated with the property ID into a buffer.
/// </summary>
/// <remarks>
///     <para>
///         Requires an active script context.
///     </para>
///     <para>
///         When size of the `buffer` is unknown,
///         `buffer` argument can be nullptr.
///         `length` argument will return the size needed.
///     </para>
/// </remarks>
/// <param name="propertyId">The property ID to get the name of.</param>
/// <param name="buffer">The buffer holding the name associated with the property ID, encoded as utf8</param>
/// <param name="bufferSize">Size of the buffer.</param>
/// <param name="written">Total number of characters written or to be written</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCopyPropertyId(
        _In_ JsPropertyIdRef propertyId,
        _Out_ char* buffer,
        _In_ size_t bufferSize,
        _Out_ size_t* length);

/// <summary>
///     Serializes a parsed script to a buffer than can be reused.
/// </summary>
/// <remarks>
///     <para>
///     <c>JsSerializeScript</c> parses a script and then stores the parsed form of the script in a
///     runtime-independent format. The serialized script then can be deserialized in any
///     runtime without requiring the script to be re-parsed.
///     </para>
///     <para>
///     Requires an active script context.
///     </para>
///     <para>
///         Script source can be either JavascriptString or JavascriptExternalArrayBuffer.
///         In case it is an ExternalArrayBuffer, and the encoding of the buffer is Utf16,
///         JsParseScriptAttributeArrayBufferIsUtf16Encoded is expected on parseAttributes.
///     </para>
///     <para>
///         Use JavascriptExternalArrayBuffer with Utf8/ASCII script source
///         for better performance and smaller memory footprint.
///     </para>
/// </remarks>
/// <param name="script">The script to serialize</param>
/// <param name="buffer">ArrayBuffer</param>
/// <param name="parseAttributes">Encoding for the script.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsSerialize(
        _In_ JsValueRef script,
        _Out_ JsValueRef *buffer,
        _In_ JsParseScriptAttributes parseAttributes);

/// <summary>
///     Parses a serialized script and returns a function representing the script.
///     Provides the ability to lazy load the script source only if/when it is needed.
/// </summary>
/// <remarks>
///     <para>
///     Requires an active script context.
///     </para>
/// </remarks>
/// <param name="buffer">The serialized script as an ArrayBuffer (preferably ExternalArrayBuffer).</param>
/// <param name="scriptLoadCallback">
///     Callback called when the source code of the script needs to be loaded.
///     This is an optional parameter, set to null if not needed.
/// </param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
///     This context will passed into scriptLoadCallback.
/// </param>
/// <param name="sourceUrl">The location the script came from.</param>
/// <param name="result">A function representing the script code.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsParseSerialized(
        _In_ JsValueRef buffer,
        _In_ JsSerializedLoadScriptCallback scriptLoadCallback,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _Out_ JsValueRef *result);

/// <summary>
///     Runs a serialized script.
///     Provides the ability to lazy load the script source only if/when it is needed.
/// </summary>
/// <remarks>
///     <para>
///     Requires an active script context.
///     </para>
///     <para>
///     The runtime will detach the data from the buffer and hold on to it until all
///     instances of any functions created from the buffer are garbage collected.
///     </para>
/// </remarks>
/// <param name="buffer">The serialized script as an ArrayBuffer (preferably ExternalArrayBuffer).</param>
/// <param name="scriptLoadCallback">Callback called when the source code of the script needs to be loaded.</param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
///     This context will passed into scriptLoadCallback.
/// </param>
/// <param name="sourceUrl">The location the script came from.</param>
/// <param name="result">
///     The result of running the script, if any. This parameter can be null.
/// </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsRunSerialized(
        _In_ JsValueRef buffer,
        _In_ JsSerializedLoadScriptCallback scriptLoadCallback,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _Out_ JsValueRef *result);

/// <summary>
///     Gets the state of a given Promise object.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="promise">The Promise object.</param>
/// <param name="state">The current state of the Promise.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsGetPromiseState(
        _In_ JsValueRef promise,
        _Out_ JsPromiseState *state);

/// <summary>
///     Gets the result of a given Promise object.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="promise">The Promise object.</param>
/// <param name="result">The result of the Promise.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsGetPromiseResult(
        _In_ JsValueRef promise,
        _Out_ JsValueRef *result);

/// <summary>
///     Creates a new JavaScript Promise object.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="promise">The new Promise object.</param>
/// <param name="resolveFunction">The function called to resolve the created Promise object.</param>
/// <param name="rejectFunction">The function called to reject the created Promise object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCreatePromise(
        _Out_ JsValueRef *promise,
        _Out_ JsValueRef *resolveFunction,
        _Out_ JsValueRef *rejectFunction);

/// <summary>
///     A weak reference to a JavaScript value.
/// </summary>
/// <remarks>
///     A value with only weak references is available for garbage-collection. A strong reference
///     to the value (<c>JsValueRef</c>) may be obtained from a weak reference if the value happens
///     to still be available.
/// </remarks>
typedef JsRef JsWeakRef;

/// <summary>
///     Creates a weak reference to a value.
/// </summary>
/// <param name="value">The value to be referenced.</param>
/// <param name="weakRef">Weak reference to the value.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCreateWeakReference(
        _In_ JsValueRef value,
        _Out_ JsWeakRef* weakRef);

/// <summary>
///     Gets a strong reference to the value referred to by a weak reference.
/// </summary>
/// <param name="weakRef">A weak reference.</param>
/// <param name="value">Reference to the value, or <c>JS_INVALID_REFERENCE</c> if the value is
///     no longer available.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsGetWeakReferenceValue(
        _In_ JsWeakRef weakRef,
        _Out_ JsValueRef* value);

/// <summary>
///     Creates a Javascript SharedArrayBuffer object with external backing storage.
/// </summary>
/// <remarks>
///     Requires an active script context. The finalizeCallback runs once when the
///     last reference to the underlying shared contents is released (from any
///     runtime or content handle). Because that final release may occur during
///     a GC sweep on any thread (including a foreign runtime's GC or
///     <c>JsReleaseSharedArrayBufferContentHandle</c>), <c>finalizeCallback</c> must
///     be thread-safe and must not touch JS or call JsRT APIs.
///     When <c>byteLength</c> is non-zero, <c>data</c> should be 8-byte aligned so
///     <c>Atomics</c> operations on 32-bit/64-bit TypedArray views do not fault on
///     strict-alignment architectures such as ARM64.
/// </remarks>
/// <param name="data">The backing storage pointer (may be null only if byteLength is 0; should be 8-byte aligned when non-null).</param>
/// <param name="byteLength">The length in bytes of the backing storage.</param>
/// <param name="finalizeCallback">Optional callback invoked when the last shared reference is released.</param>
/// <param name="callbackState">User state pointer passed to finalizeCallback.</param>
/// <param name="result">The new SharedArrayBuffer object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateExternalSharedArrayBuffer(
    _Pre_maybenull_ _Pre_writable_byte_size_(byteLength) void *data,
    _In_ unsigned int byteLength,
    _In_opt_ JsFinalizeCallback finalizeCallback,
    _In_opt_ void *callbackState,
    _Out_ JsValueRef *result);

/// <summary>
///     Creates a Javascript SharedArrayBuffer object with shared content get from JsGetSharedArrayBufferContent.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="sharedContents">
///     The storage object of a SharedArrayBuffer which can be shared between multiple thread.
/// </param>
/// <param name="result">The new SharedArrayBuffer object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateSharedArrayBufferWithSharedContent(
    _In_ JsSharedArrayBufferContentHandle sharedContents,
    _Out_ JsValueRef *result);

/// <summary>
///     Get the storage object from a SharedArrayBuffer.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="sharedArrayBuffer">The SharedArrayBuffer object.</param>
/// <param name="sharedContents">
///     The storage object of a SharedArrayBuffer which can be shared between multiple thread.
///     User should call JsReleaseSharedArrayBufferContentHandle after finished using it.
/// </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetSharedArrayBufferContent(
    _In_ JsValueRef sharedArrayBuffer,
    _Out_ JsSharedArrayBufferContentHandle *sharedContents);

/// <summary>
///     Decrease the reference count on a SharedArrayBuffer storage object.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="sharedContents">
///     The storage object of a SharedArrayBuffer which can be shared between multiple thread.
/// </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsReleaseSharedArrayBufferContentHandle(
    _In_ JsSharedArrayBufferContentHandle sharedContents);

/// <summary>
///     Determines whether an object has a non-inherited property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that may contain the property.</param>
/// <param name="propertyId">The ID of the property.</param>
/// <param name="hasOwnProperty">Whether the object has the non-inherited property.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsHasOwnProperty(
        _In_ JsValueRef object,
        _In_ JsPropertyIdRef propertyId,
        _Out_ bool *hasOwnProperty);

/// <summary>
///     Determines whether an object has a non-inherited property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that may contain the item.</param>
/// <param name="index">The index to find.</param>
/// <param name="hasOwnProperty">Whether the object has the non-inherited
/// property.</param> <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code
///     otherwise.
/// </returns>
CHAKRA_API
    JsHasOwnItem(
        _In_ JsValueRef object,
        _In_ uint32_t index,
        _Out_ bool* hasOwnItem);

    /// <summary>
///     Write JS string value into char string buffer without a null terminator
/// </summary>
/// <remarks>
///     <para>
///         When size of the `buffer` is unknown,
///         `buffer` argument can be nullptr.
///         In that case, `written` argument will return the length needed.
///     </para>
///     <para>
///         When start is out of range or &lt; 0, returns JsErrorInvalidArgument
///         and `written` will be equal to 0.
///         If calculated length is 0 (It can be due to string length or `start`
///         and length combination), then `written` will be equal to 0 and call
///         returns JsNoError
///     </para>
///     <para>
///         The JS string `value` will be converted one utf16 code point at a time,
///         and if it has code points that do not fit in one byte, those values
///         will be truncated.
///     </para>
/// </remarks>
/// <param name="value">JavascriptString value</param>
/// <param name="start">Start offset of buffer</param>
/// <param name="length">Number of characters to be written</param>
/// <param name="buffer">Pointer to buffer</param>
/// <param name="written">Total number of characters written</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCopyStringOneByte(
    _In_ JsValueRef value,
    _In_ int start,
    _In_ int length,
    _Out_opt_ char* buffer,
    _Out_opt_ size_t* written);

/// <summary>
///     Obtains frequently used properties of a data view.
/// </summary>
/// <param name="dataView">The data view instance.</param>
/// <param name="arrayBuffer">The ArrayBuffer backstore of the view.</param>
/// <param name="byteOffset">The offset in bytes from the start of arrayBuffer referenced by the array.</param>
/// <param name="byteLength">The number of bytes in the array.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsGetDataViewInfo(
        _In_ JsValueRef dataView,
        _Out_opt_ JsValueRef *arrayBuffer,
        _Out_opt_ unsigned int *byteOffset,
        _Out_opt_ unsigned int *byteLength);

/// <summary>
///     Determine if one JavaScript value is less than another JavaScript value.
/// </summary>
/// <remarks>
///     <para>
///     This function is equivalent to the <c>&lt;</c> operator in Javascript.
///     </para>
///     <para>
///     Requires an active script context.
///     </para>
/// </remarks>
/// <param name="object1">The first object to compare.</param>
/// <param name="object2">The second object to compare.</param>
/// <param name="result">Whether object1 is less than object2.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsLessThan(
        _In_ JsValueRef object1,
        _In_ JsValueRef object2,
        _Out_ bool *result);

/// <summary>
///     Determine if one JavaScript value is less than or equal to another JavaScript value.
/// </summary>
/// <remarks>
///     <para>
///     This function is equivalent to the <c>&lt;=</c> operator in Javascript.
///     </para>
///     <para>
///     Requires an active script context.
///     </para>
/// </remarks>
/// <param name="object1">The first object to compare.</param>
/// <param name="object2">The second object to compare.</param>
/// <param name="result">Whether object1 is less than or equal to object2.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsLessThanOrEqual(
        _In_ JsValueRef object1,
        _In_ JsValueRef object2,
        _Out_ bool *result);

/// <summary>
///     Creates a new object (with prototype) that stores some external data.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="data">External data that the object will represent. May be null.</param>
/// <param name="finalizeCallback">
///     A callback for when the object is finalized. May be null.
/// </param>
/// <param name="prototype">Prototype object or nullptr.</param>
/// <param name="object">The new object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsCreateExternalObjectWithPrototype(
        _In_opt_ void *data,
        _In_opt_ JsFinalizeCallback finalizeCallback,
        _In_opt_ JsValueRef prototype,
        _Out_ JsValueRef *object);

/// <summary>
///     Creates a new object (with prototype) that stores some data.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="data">External data that the object will represent. May be null.</param>
/// <param name="traceCallback">
///     A callback for when the object is traced. May be null.
/// <param name="finalizeCallback">
///     A callback for when the object is finalized. May be null.
/// </param>
/// <param name="prototype">Prototype object or nullptr.</param>
/// <param name="object">The new object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateTracedExternalObject(
    _In_opt_ void *data,
    _In_opt_ size_t inlineSlotSize,
    _In_opt_ JsTraceCallback traceCallback,
    _In_opt_ JsFinalizeCallback finalizeCallback,
    _In_opt_ JsValueRef prototype,
    _Out_ JsValueRef *object);

/// <summary>
///     Creates a new object (with prototype) that stores some external data and also supports interceptors.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="data">External data that the object will represent. May be null.</param>
/// <param name="finalizeCallback">
///     A callback for when the object is finalized. May be null.
/// </param>
/// <param name="prototype">Prototype object or nullptr.</param>
/// <param name="object">The new object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateCustomExternalObject(
    _In_opt_ void *data,
    _In_opt_ size_t inlineSlotSize,
    _In_opt_ JsTraceCallback traceCallback,
    _In_opt_ JsFinalizeCallback finalizeCallback,
    _Inout_opt_ JsGetterSetterInterceptor ** getterSetterInterceptor,
    _In_opt_ JsValueRef prototype,
    _Out_ JsValueRef * object);

/// <summary>
///     Returns a reference to the Array.Prototype.forEach function. The function is created if it's not already present.
/// </summary>
/// <param name="result">A reference to the Array.Prototype.forEach function.</param>
CHAKRA_API
JsGetArrayForEachFunction(_Out_ JsValueRef * result);

/// <summary>
///     Returns a reference to the Array.Prototype.keys function. The function is created if it's not already present.
/// </summary>
/// <param name="result">A reference to the Array.Prototype.keys function.</param>
CHAKRA_API
JsGetArrayKeysFunction(_Out_ JsValueRef * result);

/// <summary>
///     Returns a reference to the Array.Prototype.values function. The function is created if it's not already present.
/// </summary>
/// <param name="result">A reference to the Array.Prototype.values function.</param>
CHAKRA_API
JsGetArrayValuesFunction(_Out_ JsValueRef * result);

/// <summary>
///     Returns a reference to the Array.Prototype.entries function. The function is created if it's not already present.
/// </summary>
/// <param name="result">A reference to the Array.Prototype.entries function.</param>
CHAKRA_API
JsGetArrayEntriesFunction(_Out_ JsValueRef * result);

/// <summary>
///     Returns the property id of the Symbol.iterator property.
/// </summary>
/// <param name="propertyId">The property id of the Symbol.iterator property.</param>
CHAKRA_API
JsGetPropertyIdSymbolIterator(_Out_ JsPropertyIdRef * propertyId);

/// <summary>
///     Gets the property ID associated with the well-known Symbol.toPrimitive symbol.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="propertyId">The property ID for Symbol.toPrimitive.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetPropertyIdSymbolToPrimitive(_Out_ JsPropertyIdRef * propertyId);

/// <summary>
///     Returns a reference to the Javascript error prototype object.
/// </summary>
/// <param name="result">A reference to the Javascript error prototype object.</param>
CHAKRA_API
JsGetErrorPrototype(_Out_ JsValueRef * result);

/// <summary>
///     Returns a reference to the Javascript iterator prototype object.
/// </summary>
/// <param name="result">A reference to the Javascript iterator prototype object.</param>
CHAKRA_API
JsGetIteratorPrototype(_Out_ JsValueRef * result);

/// <summary>
///      Returns a value that indicates whether an object is callable.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object to test.</param>
/// <param name="isConstructor">If the object is callable, <c>true</c>, <c>false</c> otherwise.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsIsCallable(
    _In_ JsValueRef object,
    _Out_ bool *isCallable);

/// <summary>
///      Returns a value that indicates whether an object is a constructor.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object to test.</param>
/// <param name="isConstructor">If the object is a constructor, <c>true</c>, <c>false</c> otherwise.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsIsConstructor(
    _In_ JsValueRef object,
    _Out_ bool *isConstructor);

/// <summary>
///     Clones an object
/// </summary>
/// <param name="source">The original object.</param>
/// <param name="clonedObject">
///     Pointer to the cloned object.
/// </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCloneObject(
    _In_ JsValueRef source,
    _Out_ JsValueRef* clonedObject);

/// <summary>
///     Determines whether an object has a private property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that may contain the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="hasProperty">Whether the object (or a prototype) has the property.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsPrivateHasProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _Out_ bool *hasProperty);

/// <summary>
///     Gets an object's private property
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that contains the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="value">The value of the property.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsPrivateGetProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _Out_ JsValueRef *value);

/// <summary>
///     Puts an object's private property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that contains the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="value">The new value of the property.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsPrivateSetProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _In_ JsValueRef value);

/// <summary>
///     Deletes an object's private property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that contains the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="result">Whether the property was deleted.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsPrivateDeleteProperty(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _Out_ JsValueRef *result);

/// <summary>
///     Gets an object's property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that contains the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="value">The value of the property.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsObjectGetProperty(
        _In_ JsValueRef object,
        _In_ JsValueRef key,
        _Out_ JsValueRef *value);

/// <summary>
///     Puts an object's property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that contains the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="value">The new value of the property.</param>
/// <param name="useStrictRules">The property set should follow strict mode rules.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsObjectSetProperty(
        _In_ JsValueRef object,
        _In_ JsValueRef key,
        _In_ JsValueRef value,
        _In_ bool useStrictRules);

/// <summary>
///     Determines whether an object has a property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that may contain the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="hasProperty">Whether the object (or a prototype) has the property.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsObjectHasProperty(
        _In_ JsValueRef object,
        _In_ JsValueRef key,
        _Out_ bool *hasProperty);

/// <summary>
///     Defines a new object's own property from a property descriptor.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that has the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="propertyDescriptor">The property descriptor.</param>
/// <param name="result">Whether the property was defined.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsObjectDefineProperty(
        _In_ JsValueRef object,
        _In_ JsValueRef key,
        _In_ JsValueRef propertyDescriptor,
        _Out_ bool *result);

/// <summary>
///     Defines a new object's own property from a property descriptor.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that has the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="propertyDescriptor">The property descriptor.</param>
/// <param name="result">Whether the property was defined.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsObjectDefinePropertyFull(
    _In_ JsValueRef object,
    _In_ JsValueRef key,
    _In_opt_ JsValueRef value,
    _In_opt_ JsValueRef getter,
    _In_opt_ JsValueRef setter,
    _In_ bool writable,
    _In_ bool enumerable,
    _In_ bool configurable,
    _Out_ bool *result);

/// <summary>
///     Deletes an object's property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that contains the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="useStrictRules">The property set should follow strict mode rules.</param>
/// <param name="result">Whether the property was deleted.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsObjectDeleteProperty(
        _In_ JsValueRef object,
        _In_ JsValueRef key,
        _In_ bool useStrictRules,
        _Out_ JsValueRef *result);

/// <summary>
///     Gets a property descriptor for an object's own property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that has the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="propertyDescriptor">The property descriptor.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsObjectGetOwnPropertyDescriptor(
        _In_ JsValueRef object,
        _In_ JsValueRef key,
        _Out_ JsValueRef *propertyDescriptor);

/// <summary>
///     Determines whether an object has a non-inherited property.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object that may contain the property.</param>
/// <param name="key">The key (JavascriptString or JavascriptSymbol) to the property.</param>
/// <param name="hasOwnProperty">Whether the object has the non-inherited property.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsObjectHasOwnProperty(
        _In_ JsValueRef object,
        _In_ JsValueRef key,
        _Out_ bool *hasOwnProperty);

/// <summary>
///     Sets whether any action should be taken when a promise is rejected with no reactions
///     or a reaction is added to a promise that was rejected before it had reactions.
///     By default in either of these cases nothing occurs.
///     This function allows you to specify if something should occur and provide a callback
///     to implement whatever should occur.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="promiseRejectionTrackerCallback">The callback function being set.</param>
/// <param name="callbackState">
///     User provided state that will be passed back to the callback.
/// </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsSetHostPromiseRejectionTracker(
        _In_ JsHostPromiseRejectionTrackerCallback promiseRejectionTrackerCallback, 
        _In_opt_ void *callbackState);

/// <summary>
///     Sets a Promise lifecycle hook callback for the current script context.
/// </summary>
/// <remarks>
///     Requires an active script context. Pass <c>NULL</c> for <c>promiseHook</c>
///     to unregister the hook with zero overhead on subsequent Promise operations.
/// </remarks>
/// <param name="promiseHook">The Promise lifecycle callback, or <c>NULL</c> to clear.</param>
/// <param name="callbackState">
///     User provided state that will be passed back to the callback.
/// </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsSetPromiseHook(
        _In_opt_ JsPromiseHookCallback promiseHook,
        _In_opt_ void *callbackState);

/// <summary>
///     Gets the continuation-preserved embedder data for the current script context.
/// </summary>
/// <remarks>
///     Requires an active script context. Returns the JavaScript <c>undefined</c> value
///     when no embedder data is currently set.
/// </remarks>
/// <param name="data">The current continuation-preserved embedder data value.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsGetContinuationPreservedEmbedderData(
        _Out_ JsValueRef *data);

/// <summary>
///     Sets the continuation-preserved embedder data for the current script context.
/// </summary>
/// <remarks>
///     Requires an active script context. The stored value is automatically captured
///     when Promise reactions (<c>Promise.prototype.then</c>, <c>await</c>, <c>for await</c>)
///     or thenable resolution tasks are created, restored while those continuations execute,
///     and cleared when <c>data</c> is <c>NULL</c> (<c>JS_INVALID_REFERENCE</c>) or the
///     JavaScript <c>undefined</c> value.
/// </remarks>
/// <param name="data">The JavaScript value to store, or <c>NULL</c>/<c>undefined</c> to clear.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsSetContinuationPreservedEmbedderData(
        _In_opt_ JsValueRef data);

/// <summary>
///     Retrieve the namespace object for a module.
/// </summary>
/// <remarks>
///     Requires an active script context and that the module has already been evaluated.
/// </remarks>
/// <param name="requestModule">The JsModuleRecord for which the namespace is being requested.</param>
/// <param name="moduleNamespace">A JsValueRef - the requested namespace object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsGetModuleNamespace(
        _In_ JsModuleRecord requestModule,
        _Outptr_result_maybenull_ JsValueRef *moduleNamespace);

/// <summary>
///     Determines if a provided object is a JavscriptProxy Object and
///     provides references to a Proxy's target and handler.
/// </summary>
/// <remarks>
///     Requires an active script context.
///     If object is not a Proxy object the target and handler parameters are not touched.
///     If nullptr is supplied for target or handler the function returns after
///     setting the isProxy value.
///     If the object is a revoked Proxy target and handler are set to JS_INVALID_REFERENCE.
///     If it is a Proxy object that has not been revoked target and handler are set to the
///     the object's target and handler.
/// </remarks>
/// <param name="object">The object that may be a Proxy.</param>
/// <param name="isProxy">Pointer to a Boolean - is the object a proxy?</param>
/// <param name="target">Pointer to a JsValueRef - the object's target.</param>
/// <param name="handler">Pointer to a JsValueRef - the object's handler.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsGetProxyProperties(
        _In_ JsValueRef object,
        _Out_ bool* isProxy,
        _Out_opt_ JsValueRef* target,
        _Out_opt_ JsValueRef* handler);

/// <summary>
///     Parses a script and stores the generated parser state cache into a buffer which can be reused.
/// </summary>
/// <remarks>
///     <para>
///     <c>JsSerializeParserState</c> parses a script and then stores a cache of the parser state
///     in a runtime-independent format. The parser state may be deserialized in any runtime along
///     with the same script to skip the initial parse phase.
///     </para>
///     <para>
///         Requires an active script context.
///     </para>
///     <para>
///         Script source can be either JavascriptString or JavascriptExternalArrayBuffer.
///         In case it is an ExternalArrayBuffer, and the encoding of the buffer is Utf16,
///         JsParseScriptAttributeArrayBufferIsUtf16Encoded is expected on parseAttributes.
///     </para>
///     <para>
///         Use JavascriptExternalArrayBuffer with Utf8/ASCII script source
///         for better performance and smaller memory footprint.
///     </para>
/// </remarks>
/// <param name="scriptVal">The script to parse.</param>
/// <param name="bufferVal">The buffer to put the serialized parser state cache into.</param>
/// <param name="parseAttributes">Encoding for the script.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsSerializeParserState(
        _In_ JsValueRef scriptVal,
        _Out_ JsValueRef *bufferVal,
        _In_ JsParseScriptAttributes parseAttributes);

/// <summary>
///     Deserializes the cache of initial parser state and (along with the same
///     script source) executes the script and returns the result.
/// </summary>
/// <remarks>
///     <para>
///         Requires an active script context.
///     </para>
///     <para>
///         Script source can be either JavascriptString or JavascriptExternalArrayBuffer.
///         In case it is an ExternalArrayBuffer, and the encoding of the buffer is Utf16,
///         JsParseScriptAttributeArrayBufferIsUtf16Encoded is expected on parseAttributes.
///     </para>
///     <para>
///         Use JavascriptExternalArrayBuffer with Utf8/ASCII script source
///         for better performance and smaller memory footprint.
///     </para>
/// </remarks>
/// <param name="script">The script to run.</param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
/// </param>
/// <param name="sourceUrl">The location the script came from</param>
/// <param name="parseAttributes">Attribute mask for parsing the script</param>
/// <param name="parserState">
///     A buffer containing a cache of the parser state generated by <c>JsSerializeParserState</c>.
/// </param>
/// <param name="result">The result of the script, if any. This parameter can be null.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsRunScriptWithParserState(
        _In_ JsValueRef script,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _In_ JsParseScriptAttributes parseAttributes,
        _In_ JsValueRef parserState,
        _Out_ JsValueRef * result);

/// <summary>
///     Deserializes the cache of initial parser state and (along with the same
///     script source) returns a function representing that script.
/// </summary>
/// <remarks>
///     <para>
///         Requires an active script context.
///     </para>
///     <para>
///         Script source can be either JavascriptString or JavascriptExternalArrayBuffer.
///         In case it is an ExternalArrayBuffer, and the encoding of the buffer is Utf16,
///         JsParseScriptAttributeArrayBufferIsUtf16Encoded is expected on parseAttributes.
///     </para>
///     <para>
///         Use JavascriptExternalArrayBuffer with Utf8/ASCII script source
///         for better performance and smaller memory footprint.
///     </para>
/// </remarks>
/// <param name="script">The script to deserialize.</param>
/// <param name="sourceContext">
///     A cookie identifying the script that can be used by debuggable script contexts.
/// </param>
/// <param name="sourceUrl">The location the script came from</param>
/// <param name="parseAttributes">Attribute mask for parsing the script</param>
/// <param name="parserState">
///     A buffer containing a cache of the parser state generated by <c>JsSerializeParserState</c>.
/// </param>
/// <param name="result">A function representing the script. This parameter can be null.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
    JsDeserializeParserState(
        _In_ JsValueRef script,
        _In_ JsSourceContext sourceContext,
        _In_ JsValueRef sourceUrl,
        _In_ JsParseScriptAttributes parseAttributes,
        _In_ JsValueRef parserState,
        _Out_ JsValueRef* result);

typedef void (CHAKRA_CALLBACK *JsBeforeSweepCallback)(_In_opt_ void *callbackState);

CHAKRA_API
    JsSetRuntimeBeforeSweepCallback(
        _In_ JsRuntimeHandle runtimeHandle,
        _In_opt_ void *callbackState,
        _In_ JsBeforeSweepCallback beforeSweepCallback);

CHAKRA_API
JsSetRuntimeDomWrapperTracingCallbacks(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ JsRef wrapperTracingState,
    _In_ JsDOMWrapperTracingCallback wrapperTracingCallback,
    _In_ JsDOMWrapperTracingDoneCallback wrapperTracingDoneCallback,
    _In_ JsDOMWrapperTracingEnterFinalPauseCallback enterFinalPauseCallback);

CHAKRA_API
JsTraceExternalReference(
        _In_ JsRuntimeHandle runtimeHandle,
        _In_ JsValueRef value
    );

CHAKRA_API
JsAllocRawData(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ size_t sizeInBytes,
    _In_ bool zeroed,
    _Out_ JsRef * buffer
);

/// <summary>
///     A callback function to ask host to re-allocated buffer to the new size when the current buffer is full
/// </summary>
/// <param name="state">Pointer representing state of the serializer</param>
/// <param name="oldBuffer">An old memory buffer, which may be null, to be reallocated</param>
/// <param name="allocatedSize">Request host to allocate buffer of this size</param>
/// <param name="arrayBuffer">Actual size of the new buffer</param>
/// <returns>
///     New buffer will be returned upon success, null otherwise.
/// </returns>
typedef byte * (CHAKRA_CALLBACK *ReallocateBufferMemoryFunc)(void* state, byte *oldBuffer, size_t newSize, size_t *allocatedSize);

/// <summary>
///     A callback to ask host write current Host object to the serialization buffer.
/// </summary>
/// <returns>
///     A Boolean true is returned upon success, false otherwise.
/// </returns>
typedef bool (CHAKRA_CALLBACK *WriteHostObjectFunc)(void* state, void* hostObject);

/// <summary>
///     Initialize Serialization of the object.
/// </summary>
/// <param name="reallocateBufferMemory">A callback function to ask host to re-allocated buffer to the new size when the current buffer is full</param>
/// <param name="writeHostObject">A callback function to interact with host during serialization</param>
/// <param name="writeHostObject">A state object to pass to callback functions</param>
/// <param name="serializerHandle">A handle which provides various functionalities to serialize objects</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarSerializer(
    _In_ ReallocateBufferMemoryFunc reallocateBufferMemory,
    _In_ WriteHostObjectFunc writeHostObject,
    _In_opt_ void * callbackState,
    _Out_ JsVarSerializerHandle *serializerHandle);

/// <summary>
///     Write raw bytes to the buffer.
/// </summary>
/// <param name="source">Source byte buffer</param>
/// <param name="length">Length of bytes to write from source raw byte buffer</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarSerializerWriteRawBytes(
    _In_ JsVarSerializerHandle serializerHandle,
    _In_ const void* source,
    _In_ size_t length);

/// <summary>
///     A method to serialize given Javascript object to the serialization buffer
/// </summary>
/// <param name="rootObject">A Javascript object to be serialized</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarSerializerWriteValue(
    _In_ JsVarSerializerHandle serializerHandle,
    _In_ JsValueRef rootObject);

/// <summary>
///     A method to pass on the current serialized buffer (this buffer was allocated using ReallocateBufferMemory) to host.
/// </summary>
/// <param name="data">A buffer which holds current serialized data</param>
/// <param name="dataLength">Length of the buffer</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarSerializerReleaseData(
    _In_ JsVarSerializerHandle serializerHandle,
    _Out_ byte** data,
    _Out_ size_t *dataLength);

/// <summary>
///     Detach all array buffers which were passed using SetTransferableVars.
/// </summary>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarSerializerDetachArrayBuffer(_In_ JsVarSerializerHandle serializerHandle);

/// <summary>
///     Host provides all the objects which has transferable semantics (Such as ArrayBuffers).
/// </summary>
/// <param name="transferableVars">An array of transferable objects</param>
/// <param name="transferableVarsCount">Length of transferableVars array </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarSerializerSetTransferableVars(
    _In_ JsVarSerializerHandle serializerHandle,
    _In_opt_ JsValueRef *transferableVars,
    _In_ size_t transferableVarsCount);

/// <summary>
///     Free current object (which was created upon JsVarSerializer) when the serialization is done. SerializerHandleBase object should not be used further after FreeSelf call.
/// </summary>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarSerializerFree(_In_ JsVarSerializerHandle serializerHandle);

/// <summary>
///     A callback to ask host to read the current data from the serialization buffer as a Host object.
/// </summary>
/// <returns>
///     A valid host object is returned upon success, an exception is thrown otherwise.
/// </returns>
typedef JsValueRef(CHAKRA_CALLBACK *ReadHostObjectFunc)(void* state);

/// <summary>
///     A callback to ask host to retrieve SharedArrayBuffer object from given ID.
/// </summary>
/// <param name="id">An ID, which was provided by SerializerCallbackBase::GetSharedArrayBufferId method</param>
/// <returns>
///     A valid SharedArrayBuffer is returned upon success, an exception is thrown otherwise.
/// </returns>
typedef JsValueRef(CHAKRA_CALLBACK *GetSharedArrayBufferFromIdFunc)(void* state, uint32_t id);

/// <summary>
///     Initiate Deserialization of the memory buffer to a Javascript object.
/// </summary>
/// <param name="data">A memory buffer which holds the serialized data</param>
/// <param name="size">Length of the passed data in bytes</param>
/// <param name="ReadHostObjectFunc">A callback to ask host to read the current data from the serialization buffer as a Host object.</param>
/// <param name="GetSharedArrayBufferFromIdFunc">A callback to ask host to retrieve SharedArrayBuffer object from given ID.</param>
/// <param name="callbackState">A callback object to interact with host during deserialization</param>
/// <param name="deserializerHandle">A handle which provides various functionalities to deserailize a buffer to an object</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarDeserializer(
    _In_ void *data,
    _In_ size_t size,
    _In_ ReadHostObjectFunc readHostObject,
    _In_ GetSharedArrayBufferFromIdFunc getSharedArrayBufferFromId,
    _In_opt_ void* callbackState,
    _Out_ JsVarDeserializerHandle *deserializerHandle);

/// <summary>
///     A method to read bytes from the serialized buffer. Caller should not allocate the data buffer.
/// </summary>
/// <param name="length">Advance current buffer's position by length</param>
/// <param name="data">The data will be pointing to the raw serialized buffer</param>
/// <returns>
///     A Boolean value true is returned upon success, false otherwise.
/// </returns>
CHAKRA_API
JsVarDeserializerReadRawBytes(_In_ JsVarDeserializerHandle deserializerHandle, _In_ size_t length, _Out_ void **data);

/// <summary>
///     A method to read bytes from the serialized buffer. Caller must allocate data buffer by length.
/// </summary>
/// <param name="length">Length of data buffer</param>
/// <param name="data">data buffer to be populated from the serialized buffer till the given length</param>
/// <returns>
///     A Boolean value true is returned upon success, false otherwise.
/// </returns>
CHAKRA_API
JsVarDeserializerReadBytes(_In_ JsVarDeserializerHandle deserializerHandle, _In_ size_t length, _Out_ void **data);

/// <summary>
///     Deserialized current buffer and pass the root object.
/// </summary>
/// <returns>
///     A valid Javascript object is returned upon success, an exception is thrown otherwise.
/// </returns>
CHAKRA_API
JsVarDeserializerReadValue(_In_ JsVarDeserializerHandle deserializerHandle, _Out_ JsValueRef* value);

/// <summary>
///     Host provides all the objects which has transferable semantics (Such as ArrayBuffers).
/// </summary>
/// <param name="transferableVars">An array of transferable objects</param>
/// <param name="transferableVarsCount">Length of transferableVars array </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarDeserializerSetTransferableVars(_In_ JsVarDeserializerHandle deserializerHandle, _In_opt_ JsValueRef *transferableVars, _In_ size_t transferableVarsCount);

/// <summary>
///     Free current object (which was created upon JsVarSerializer) when the serialization is done. JsVarSerializerHandle object should not be used further after FreeSelf call.
/// </summary>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsVarDeserializerFree(_In_ JsVarDeserializerHandle deserializerHandle);

/// <summary>
///     Extract extra info stored from an ArrayBuffer object
/// </summary>
/// <param name="arrayBuffer">An ArrayBuffer from which the extrainfor needed to extracted</param>
/// <param name="extraInfo">The host information (some flags such as object externalized, detached) stored in the object</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetArrayBufferExtraInfo(
    _In_ JsValueRef arrayBuffer,
    _Out_ char *extraInfo);

/// <summary>
///     Set Extra info (host data) to an ArrayBuffer object.
/// </summary>
/// <param name="arrayBuffer">An ArrayBuffer on which the host information will be stored</param>
/// <param name="extraInfo">The host data</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsSetArrayBufferExtraInfo(
    _In_ JsValueRef arrayBuffer,
    _In_ char extraInfo);

/// <summary>
///     Neuter current ArrayBuffer
/// </summary>
/// <param name="arrayBuffer">An ArrayBuffer which will be neutered </param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsDetachArrayBuffer(
    _In_ JsValueRef arrayBuffer);

/// <summary>
///     Determines whether an ArrayBuffer is detached.
/// </summary>
/// <remarks>
///     Requires an active script context. Returns <c>JsErrorInvalidArgument</c>
///     for non-ArrayBuffer values.
/// </remarks>
/// <param name="arrayBuffer">The ArrayBuffer to query.</param>
/// <param name="isDetached">Receives true if the ArrayBuffer is detached.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsIsDetachedArrayBuffer(
    _In_ JsValueRef arrayBuffer,
    _Out_ bool *isDetached);

/// <summary>
///     Creates an immutable ArrayBuffer of the given byte length.
/// </summary>
/// <remarks>
///     Requires an active script context. The returned buffer's
///     &lt;c&gt;immutable&lt;/c&gt; slot is true and it cannot be detached or resized.
/// </remarks>
/// <param name="byteLength">The number of bytes in the ArrayBuffer.</param>
/// <param name="result">The new immutable ArrayBuffer object.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateImmutableArrayBuffer(
    _In_ unsigned int byteLength,
    _Out_ JsValueRef *result);

/// <summary>
///     Deletes the value at the specified index of an object and returns the
///     [[Delete]] boolean result (matching JavaScript delete semantics).
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The object to operate on.</param>
/// <param name="index">The index to delete.</param>
/// <param name="result">Optional pointer receiving the delete result.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsDeleteIndexedPropertyWithResult(
    _In_ JsValueRef object,
    _In_ JsValueRef index,
    _Out_opt_ bool *result);

typedef void(CHAKRA_CALLBACK *ArrayBufferFreeFn)(void*);

/// <summary>
///     Returns the function which free the underlying buffer of ArrayBuffer
/// </summary>
/// <param name="arrayBuffer">An ArrayBuffer for which Free function to be returned </param>
/// <param name="freeFn">Free function will be returned</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code
///     otherwise.
/// </returns>
CHAKRA_API
JsGetArrayBufferFreeFunction(
    _In_ JsValueRef arrayBuffer,
    _Out_ ArrayBufferFreeFn* freeFn);

/// <summary>
///     Take ownership of current ArrayBuffer
/// </summary>
/// <param name="arrayBuffer">An ArrayBuffer to take ownership of</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsExternalizeArrayBuffer(
    _In_ JsValueRef arrayBuffer);

/// <summary>
///     Get host embedded data from the current object
/// </summary>
/// <param name="instance">Js object from which an embedder data to be fetched</param>
/// <param name="embedderData">An embedder data to be returned, it will be nullptr if not found</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code
///     otherwise.
/// </returns>
CHAKRA_API
JsGetEmbedderData(_In_ JsValueRef instance, _Out_ JsValueRef* embedderData);

/// <summary>
///     Set host embedded data on the current object
/// </summary>
/// <param name="instance">Js object from which an embedder data to be fetched</param>
/// <param name="embedderData">An embedder data to be set on the passed object</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code
///     otherwise.
/// </returns>
CHAKRA_API
JsSetEmbedderData(_In_ JsValueRef instance, _In_ JsValueRef embedderData);

/// <summary>
///     Creates a JavaScript BigInt primitive from a signed 64-bit integer.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="value">The signed 64-bit integer value.</param>
/// <param name="result">The newly created BigInt value.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateBigIntFromInt64(
    _In_ int64_t value,
    _Out_ JsValueRef* result);

/// <summary>
///     Creates a JavaScript BigInt primitive from an unsigned 64-bit integer.
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="value">The unsigned 64-bit integer value.</param>
/// <param name="result">The newly created BigInt value.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateBigIntFromUint64(
    _In_ uint64_t value,
    _Out_ JsValueRef* result);

/// <summary>
///     Creates a JavaScript BigInt primitive from sign bit and little-endian 64-bit magnitude words.
/// </summary>
/// <remarks>
///     Requires an active script context. Zero magnitude is canonicalized to non-negative <c>0n</c>.
/// </remarks>
/// <param name="signBit">Non-zero for negative values, zero for non-negative values.</param>
/// <param name="wordCount">Number of 64-bit words in <c>words</c>.</param>
/// <param name="words">Little-endian array of unsigned 64-bit magnitude words (may be NULL when <c>wordCount</c> is 0).</param>
/// <param name="result">The newly created BigInt value.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateBigIntFromWords(
    _In_ int signBit,
    _In_ size_t wordCount,
    _In_opt_ const uint64_t* words,
    _Out_ JsValueRef* result);

/// <summary>
///     Extracts the low 64 bits of a JavaScript BigInt primitive as a signed 64-bit integer.
/// </summary>
/// <param name="value">A JavaScript BigInt primitive value.</param>
/// <param name="result">Receives the low 64 bits in two's-complement form.</param>
/// <param name="lossless">Optional flag set to true if <c>value</c> fit losslessly in <c>int64_t</c>.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsBigIntToInt64(
    _In_ JsValueRef value,
    _Out_ int64_t* result,
    _Out_opt_ bool* lossless);

/// <summary>
///     Extracts the low 64 bits of a JavaScript BigInt primitive as an unsigned 64-bit integer.
/// </summary>
/// <param name="value">A JavaScript BigInt primitive value.</param>
/// <param name="result">Receives the low 64 bits modulo 2^64.</param>
/// <param name="lossless">Optional flag set to true if <c>value</c> fit losslessly in <c>uint64_t</c>.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsBigIntToUint64(
    _In_ JsValueRef value,
    _Out_ uint64_t* result,
    _Out_opt_ bool* lossless);

/// <summary>
///     Returns the number of 64-bit magnitude words required to represent a JavaScript BigInt primitive.
/// </summary>
/// <param name="value">A JavaScript BigInt primitive value.</param>
/// <param name="wordCount">Receives the required 64-bit word count (0 for <c>0n</c>).</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsBigIntGetWordCount(
    _In_ JsValueRef value,
    _Out_ size_t* wordCount);

/// <summary>
///     Extracts the sign bit and little-endian 64-bit magnitude words of a JavaScript BigInt primitive.
/// </summary>
/// <param name="value">A JavaScript BigInt primitive value.</param>
/// <param name="signBit">Optional pointer set to 1 if negative, 0 if non-negative.</param>
/// <param name="wordCount">On entry, capacity of <c>words</c>; on exit, total required 64-bit word count (0 for <c>0n</c>).</param>
/// <param name="words">Optional buffer receiving up to <c>min(provided, required)</c> little-endian 64-bit magnitude words.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsBigIntToWords(
    _In_ JsValueRef value,
    _Out_opt_ int* signBit,
    _Inout_ size_t* wordCount,
    _Out_opt_ uint64_t* words);

/// <summary>
///     Host evaluation callback invoked when a synthetic module record is evaluated.
/// </summary>
/// <remarks>
///     Inside this callback the host may populate exports via <c>JsSetSyntheticModuleExport</c>
///     and/or call <c>JsSetException</c> and return a failure code to abort module evaluation.
/// </remarks>
/// <param name="moduleRecord">The synthetic module record being evaluated.</param>
/// <param name="callbackState">Optional host state supplied to <c>JsCreateSyntheticModuleRecord</c>.</param>
/// <returns>
///     <c>JsNoError</c> on success, or a failure code to throw/reject evaluation.
/// </returns>
typedef JsErrorCode (CHAKRA_CALLBACK *JsSyntheticModuleEvaluationCallback)(
    _In_ JsModuleRecord moduleRecord,
    _In_opt_ void* callbackState);

/// <summary>
///     Creates a synthetic ES module record with fixed export names and a host evaluation callback.
/// </summary>
/// <remarks>
///     Requires an active script context. All export bindings are initialized to <c>undefined</c>
///     and support live updates via <c>JsSetSyntheticModuleExport</c> during or after evaluation.
/// </remarks>
/// <param name="specifier">Optional module specifier string.</param>
/// <param name="exportNames">Array of unique JavaScript string export names (may be NULL if <c>exportNameCount</c> is 0).</param>
/// <param name="exportNameCount">Number of export names in <c>exportNames</c>.</param>
/// <param name="evaluateCallback">Host callback invoked when the synthetic module evaluates.</param>
/// <param name="callbackState">Optional host state passed to <c>evaluateCallback</c>.</param>
/// <param name="moduleRecord">Receives the created synthetic module record.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsCreateSyntheticModuleRecord(
    _In_opt_ JsValueRef specifier,
    _In_reads_(exportNameCount) const JsValueRef* exportNames,
    _In_ size_t exportNameCount,
    _In_ JsSyntheticModuleEvaluationCallback evaluateCallback,
    _In_opt_ void* callbackState,
    _Outptr_result_maybenull_ JsModuleRecord* moduleRecord);

/// <summary>
///     Sets or updates the live value of a declared export on a synthetic module record.
/// </summary>
/// <param name="moduleRecord">A synthetic module record created by <c>JsCreateSyntheticModuleRecord</c>.</param>
/// <param name="exportName">A JavaScript string naming an export declared when the module was created.</param>
/// <param name="exportValue">The JavaScript value to assign to the export binding.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsSetSyntheticModuleExport(
    _In_ JsModuleRecord moduleRecord,
    _In_ JsValueRef exportName,
    _In_ JsValueRef exportValue);

/// <summary>
///     Build and runtime capability flags returned by <c>JsGetRuntimeCapabilities</c>.
/// </summary>
typedef enum _JsRuntimeCapabilities
{
    JsRuntimeCapabilityNone = 0,
    JsRuntimeCapabilityJit = 1 << 0,
    JsRuntimeCapabilityWasm = 1 << 1,
    JsRuntimeCapabilityWasm2 = 1 << 2,
    JsRuntimeCapabilityIcu = 1 << 3,
    JsRuntimeCapabilityDebugger = 1 << 4,
    JsRuntimeCapabilityNodeApi = 1 << 5,
    JsRuntimeCapabilityDebugBuild = 1 << 6,
    JsRuntimeCapabilityTestBuild = 1 << 7,
    JsRuntimeCapabilitySharedArrayBuffer = 1 << 8,
} JsRuntimeCapabilities;

/// <summary>
///     Retrieves the ChakraCore engine version and optional build commit string.
/// </summary>
/// <remarks>
///     Does not require a runtime or active script context. The optional <c>gitCommit</c>
///     string is statically owned by the library and must not be freed by the caller.
/// </remarks>
/// <param name="major">Receives the major version number.</param>
/// <param name="minor">Receives the minor version number.</param>
/// <param name="patch">Receives the patch version number.</param>
/// <param name="gitCommit">Optional pointer receiving a NUL-terminated build commit string.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetVersion(
    _Out_ unsigned int* major,
    _Out_ unsigned int* minor,
    _Out_ unsigned int* patch,
    _Out_opt_ const char** gitCommit);

/// <summary>
///     Retrieves a bitmask of <c>JsRuntimeCapabilities</c> enabled in this ChakraCore binary.
/// </summary>
/// <remarks>
///     Does not require a runtime or active script context.
/// </remarks>
/// <param name="capabilities">Receives the bitmask of supported capabilities.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetRuntimeCapabilities(
    _Out_ uint64_t* capabilities);

/// <summary>
///     Reports a signed adjustment in externally allocated native memory associated with a runtime.
/// </summary>
/// <remarks>
///     Positive adjustments increase runtime memory accounting and report GC pressure to the
///     Recycler so large native allocations behind small JS wrappers trigger timely collection.
///     Negative adjustments release previously reported memory. Saturating arithmetic prevents
///     signed overflow. Any residual balance is automatically released on runtime disposal.
/// </remarks>
/// <param name="runtimeHandle">The runtime handle whose external memory accounting is updated.</param>
/// <param name="changeInBytes">Signed byte delta (positive on allocation, negative on free).</param>
/// <param name="adjustedValue">Optional pointer receiving the updated runtime external memory total.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsAdjustExternalMemory(
    _In_ JsRuntimeHandle runtimeHandle,
    _In_ int64_t changeInBytes,
    _Out_opt_ int64_t* adjustedValue);

/// <summary>
///     Freezes a JavaScript object (equivalent to <c>Object.freeze</c>).
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The JavaScript object to freeze.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsObjectFreeze(
    _In_ JsValueRef object);

/// <summary>
///     Seals a JavaScript object (equivalent to <c>Object.seal</c>).
/// </summary>
/// <remarks>
///     Requires an active script context.
/// </remarks>
/// <param name="object">The JavaScript object to seal.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsObjectSeal(
    _In_ JsValueRef object);

/// <summary>
///     Resets process C-library, engine <c>Date</c>, and ICU <c>Intl</c> default time-zone caches.
/// </summary>
/// <remarks>
///     Call after updating <c>TZ</c> (e.g. <c>process.env.TZ</c>) so subsequent <c>Date</c>
///     and <c>Intl.DateTimeFormat</c> operations observe the new default time zone.
///     May be called with or without an active script context.
/// </remarks>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsResetTimeZoneCache(void);

/// <summary>
///     Runtime configuration options configurable via <c>JsSetRuntimeOption</c> and <c>JsGetRuntimeOption</c>.
/// </summary>
typedef enum _JsRuntimeOption
{
    /// <summary>
    ///     Enable (1) or disable (0) Error stack trace capture.
    /// </summary>
    JsRuntimeOptionErrorStackTraceEnabled = 0,
    /// <summary>
    ///     Maximum number of stack frames captured on Error instances (0..UINT32_MAX).
    /// </summary>
    JsRuntimeOptionErrorStackTraceLimit = 1,
    /// <summary>
    ///     Maximum RegExp backtracking step budget (0 = engine default).
    /// </summary>
    JsRuntimeOptionRegexBacktrackLimit = 2,
    /// <summary>
    ///     Runtime memory limit in bytes (forwards to <c>JsSetRuntimeMemoryLimit</c>/<c>JsGetRuntimeMemoryLimit</c>).
    /// </summary>
    JsRuntimeOptionMemoryLimit = 3,
    /// <summary>
    ///     Maximum script stack size in bytes (0 = engine/OS thread default; otherwise >= 64 KiB and <= 1 GiB).
    /// </summary>
    JsRuntimeOptionMaxStackSize = 4,
} JsRuntimeOption;

/// <summary>
///     Sets a runtime configuration option.
/// </summary>
/// <remarks>
///     <c>JsRuntimeOptionErrorStackTraceEnabled</c>, <c>JsRuntimeOptionErrorStackTraceLimit</c>,
///     <c>JsRuntimeOptionRegexBacktrackLimit</c>, and <c>JsRuntimeOptionMaxStackSize</c>
///     validate runtime thread affinity and return <c>JsErrorWrongThread</c> if called from
///     a thread that cannot bind <c>runtime</c>.
/// </remarks>
/// <param name="runtime">The runtime handle to configure.</param>
/// <param name="option">The option identifier from <c>JsRuntimeOption</c>.</param>
/// <param name="value">The new option value.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsSetRuntimeOption(
    _In_ JsRuntimeHandle runtime,
    _In_ JsRuntimeOption option,
    _In_ uint64_t value);

/// <summary>
///     Retrieves the current value of a runtime configuration option.
/// </summary>
/// <param name="runtime">The runtime handle to query.</param>
/// <param name="option">The option identifier from <c>JsRuntimeOption</c>.</param>
/// <param name="value">Receives the current option value.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsGetRuntimeOption(
    _In_ JsRuntimeHandle runtime,
    _In_ JsRuntimeOption option,
    _Out_ uint64_t* value);

/// <summary>
///     Host callback invoked on a foreign notifying thread when a cross-agent
///     <c>Atomics.waitAsync</c> waiter belonging to the registered runtime is woken.
/// </summary>
/// <remarks>
///     Invoked from the notifying agent's thread without holding any waiter-list lock,
///     while holding internal callback-registration synchronization.
///     Consequently, the callback MUST be non-blocking (it must not wait synchronously
///     on the registrant runtime's thread, which may be calling
///     <c>JsSetCrossAgentWakeupCallback</c> or <c>JsDisposeRuntime</c>) and MUST NOT
///     call into JS or JsRT APIs on the foreign thread. It should only post a
///     thread-safe, non-blocking wakeup notification to the registrant runtime's
///     event loop, which then calls <c>JsProcessCrossAgentWakeups</c> on the
///     registrant's thread.
/// </remarks>
/// <param name="callbackState">Host-supplied state pointer passed to <c>JsSetCrossAgentWakeupCallback</c>.</param>
typedef void (CHAKRA_CALLBACK *JsCrossAgentWakeupCallback)(
    _In_opt_ void* callbackState);

/// <summary>
///     Registers or clears a direct cross-agent <c>Atomics.waitAsync</c> wakeup hook on a runtime.
/// </summary>
/// <remarks>
///     Requires valid runtime thread affinity (returns <c>JsErrorWrongThread</c> if
///     <c>runtime</c> is currently bound to another thread).
///     When a non-null callback is registered, cross-runtime <c>Atomics.waitAsync</c> waiters
///     on this runtime do not start the 2 ms host-timer polling loop (one-shot finite timeout
///     tasks are still scheduled if a timer continuation callback is present). Clearing the
///     callback with <c>(nullptr, nullptr)</c> synchronizes with any in-flight foreign callback
///     under internal synchronization so <c>callbackState</c> can be freed safely upon return;
///     because that synchronization is held across the callback invocation,
///     <c>wakeupCallback</c> must be non-blocking and must not call JsRT.
///     Clearing the callback does not retroactively install polling monitors for
///     waiters already registered in direct-wakeup mode; a host that stops
///     receiving wakeup notifications must still call
///     <c>JsProcessCrossAgentWakeups</c> from its event loop to resolve them.
/// </remarks>
/// <param name="runtime">The runtime handle whose wakeup hook is configured.</param>
/// <param name="wakeupCallback">Wakeup callback, or <c>nullptr</c> to clear.</param>
/// <param name="callbackState">Optional host context passed to <c>wakeupCallback</c>.</param>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsSetCrossAgentWakeupCallback(
    _In_ JsRuntimeHandle runtime,
    _In_opt_ JsCrossAgentWakeupCallback wakeupCallback,
    _In_opt_ void* callbackState);

/// <summary>
///     Drains woken cross-agent <c>Atomics.waitAsync</c> waiters on the active script context's
///     runtime in FIFO notify-pass order.
/// </summary>
/// <remarks>
///     Requires an active script context on the registrant's thread.
/// </remarks>
/// <returns>
///     The code <c>JsNoError</c> if the operation succeeded, a failure code otherwise.
/// </returns>
CHAKRA_API
JsProcessCrossAgentWakeups(void);

#ifdef _WIN32
#include "ChakraCoreWindows.h"
#endif // _WIN32


#endif // _CHAKRACOREBUILD
#endif // _CHAKRACORE_H_

//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
'use strict';

// Keep the upstream harness/agent implementation, adding the native host hooks
// present in this fork. Versions and transitive dependencies are lockfile-pinned.
const ChakraAgent = require('eshost/lib/agents/chakra');
ChakraAgent.runtime = ChakraAgent.runtime.replace(/Date\.now\(\)/g, 'WScript.monotonicNow()') + `
delete $262.IsHTMLDDA;
if (typeof globalThis.setTimeout === 'undefined' &&
    typeof WScript === 'object' &&
    typeof WScript.SetTimeout === 'function') {
    globalThis.setTimeout = function(callback, delay) {
        if (arguments.length > 2) {
            var args = [];
            for (var i = 2; i < arguments.length; i++) {
                args.push(arguments[i]);
            }
            return WScript.SetTimeout(function() {
                callback.apply(undefined, args);
            }, delay === undefined ? 0 : delay);
        }
        return WScript.SetTimeout(callback, delay === undefined ? 0 : delay);
    };
}
if (typeof globalThis.clearTimeout === 'undefined' &&
    typeof WScript === 'object' &&
    typeof WScript.ClearTimeout === 'function') {
    globalThis.clearTimeout = function(id) {
        if (id !== undefined) {
            WScript.ClearTimeout(id);
        }
    };
}
$262.detachArrayBuffer = function(buffer) {
    // Already-detached buffers have no backing block to transfer; return
    // cleanly per Test262 $DETACHBUFFER expectations (e.g. after transferToImmutable).
    if (buffer && buffer.detached) {
        return;
    }
    // SerializeObject performs JsDetachArrayBuffer; Deserialize claims/releases
    // the transferred storage (bin/ch/WScriptJsrt.cpp:308-405,443-485).
    WScript.Deserialize(WScript.SerializeObject(buffer, [buffer]));
};
// test262's declaration-instantiation tests call
// assert.throws(SyntaxError, () => $262.evalScript('let x; var x;')). The
// upstream eshost chakra runtime returns a completion object instead of
// propagating ScriptEvaluation failures, which hides those required errors.
$262.evalScript = function(code) {
    WScript.LoadScript(code);
    return { type: 'normal', value: undefined };
};
if (typeof WebAssembly === 'object' && typeof WebAssembly.Module === 'function') {
    $262.AbstractModuleSource = Object.getPrototypeOf(WebAssembly.Module);
} else if (typeof WScript === 'object' && typeof WScript.GetModuleNamespace === 'function') {
    try {
        $262.AbstractModuleSource = WScript.GetModuleNamespace('<AbstractModuleSource>');
    } catch (_) {}
}
`;

const spawn = ChakraAgent.prototype.createChildProcess;
ChakraAgent.prototype.createChildProcess = async function(...args) {
    const child = await spawn.apply(this, args);
    this.exitStatus = {};
    if (child) {
        child.on('close', (code, signal) => { this.exitStatus = { code, signal }; });
    }
    return child;
};
// eshost's lib/dependencies.js caches module/fixture source by basename
// only (rawSourceCache) and never clears it, so within one run a later test
// whose fixture shares a basename with an earlier test's fixture silently
// receives the first test's source. Upstream exports rawSource.clear() but
// nothing calls it; clear before each scenario instead. This is safe with
// the 8-agent pool: ConsoleAgent.evalScript reads the cache
// (getDependencies/rawSource.get) entirely within its synchronous prefix,
// before its first await, so no other agent can interleave between the
// clear and the reads. Cost is re-reading dependency files per scenario.
const fs = require('fs');
const path = require('path');

// Parse --includes-dir=<dir> or --includes-dir <dir> from argv so -module runs
// can execute sta.js and assert.js in global scope before any imported sibling
// modules evaluate (matching Test262 INTERPRETING.md).
let globalPreludeSource = '';
let includesDir = '';
for (let i = 0; i < process.argv.length; i++) {
    const arg = process.argv[i];
    if (arg.startsWith('--includes-dir=')) {
        includesDir = arg.slice('--includes-dir='.length);
        break;
    }
    if (arg === '--includes-dir' && i + 1 < process.argv.length) {
        includesDir = process.argv[i + 1];
        break;
    }
}
if (includesDir) {
    const parts = [];
    for (const name of ['sta.js', 'assert.js']) {
        const p = path.join(includesDir, name);
        try {
            if (fs.statSync(p).isFile()) {
                parts.push(fs.readFileSync(p, 'utf8'));
            }
        } catch (_) {}
    }
    if (parts.length > 0) {
        globalPreludeSource = parts.join('\n');
    }
}

function makeModuleGlobalsLoaderSource(preludeSource) {
    return (
        'if (typeof globalThis.assert === "undefined" && ' +
        'typeof WScript === "object" && ' +
        'typeof WScript.LoadScript === "function") {\n' +
        '    WScript.LoadScript(' + JSON.stringify(preludeSource) + ');\n' +
        '}\n'
    );
}

const { rawSource } = require('eshost/lib/dependencies');
const evaluate = ChakraAgent.prototype.evalScript;
ChakraAgent.prototype.evalScript = async function(code, ...rest) {
    rawSource.clear();
    const copiedFixtures = [];
    if (this.out && code && typeof code === 'object' && code.contents && code.file) {
        // eshost's dependencies.js only discovers static import / dynamic import(...)
        // .js/.mjs/.json specifiers and reads them as UTF-8 strings. Copy referenced
        // non-JS/JSON fixture files byte-for-byte, plus .js/.mjs/.json specifiers
        // referenced via import.defer(...) (and their transitive relative imports),
        // into the agent's temp directory, then remove them after evaluation.
        const srcDir = path.resolve(path.dirname(code.file));
        const outDir = path.resolve(this.out);
        const testBase = path.basename(code.file);
        const seen = new Set();
        const isValidDest = (rel) => {
            if (!rel || seen.has(rel)) {
                return null;
            }
            const srcPath = path.resolve(srcDir, rel);
            if (!srcPath.startsWith(srcDir + path.sep)) {
                return null;
            }
            const destPath = path.resolve(outDir, rel);
            if (!destPath.startsWith(outDir + path.sep) || path.basename(destPath) === testBase) {
                return null;
            }
            return { srcPath, destPath };
        };
        const copyExtraFixtures = (sourceText, includeJsJson) => {
            const specRe = /['"](\.\/[^'"\r\n]+)['"]/g;
            let match;
            while ((match = specRe.exec(sourceText)) !== null) {
                const rel = match[1].slice(2);
                const isJsJson = /\.(?:js|mjs|json)$/.test(rel);
                if (isJsJson && !includeJsJson) {
                    continue;
                }
                const paths = isValidDest(rel);
                if (!paths) {
                    continue;
                }
                seen.add(rel);
                try {
                    if (fs.statSync(paths.srcPath).isFile() && !fs.existsSync(paths.destPath)) {
                        fs.mkdirSync(path.dirname(paths.destPath), { recursive: true });
                        fs.copyFileSync(paths.srcPath, paths.destPath);
                        copiedFixtures.push(paths.destPath);
                        if (/\.(?:js|mjs)$/.test(rel)) {
                            copyExtraFixtures(fs.readFileSync(paths.srcPath, 'utf8'), true);
                        }
                    }
                } catch (_) {
                    // Ignore missing or non-file specifiers (tests that expect load failure).
                }
            }
        };
        copyExtraFixtures(code.contents, /\bimport\s*\.\s*(?:defer|source)\s*\(|\bimport\s+source\b/.test(code.contents));

        if (code.attrs && code.attrs.flags && code.attrs.flags.module && code.attrs.flags.async &&
            code.contents.includes('function $DONE(') && code.contents.includes('function asyncTest(')) {
            // In -module runs, doneprintHandle.js defines `function $DONE` in module
            // scope rather than globalThis, while asyncHelpers.js requires an own
            // `globalThis.$DONE` property. Mirror it before asyncTest runs.
            code = {
                ...code,
                contents: code.contents.replace(
                    'function asyncTest(',
                    'if (typeof globalThis === "object" && !Object.prototype.hasOwnProperty.call(globalThis, "$DONE") && typeof $DONE === "function") { globalThis.$DONE = $DONE; }\nfunction asyncTest('
                )
            };
        }

        if (globalPreludeSource &&
            code.attrs && code.attrs.flags && code.attrs.flags.module &&
            !code.attrs.flags.raw &&
            !(code.attrs.negative && (code.attrs.negative.phase === 'parse' || code.attrs.negative.phase === 'resolution')) &&
            /\b(?:import|export)\b[^;]*\bfrom\s*['"]\.\.?\/|\bimport\s*(?:\(\s*)?['"]\.\.?\//.test(code.contents)) {
            // In -module runs, eshost prepends sta.js/assert.js to the entry module
            // body, which evaluates AFTER imported modules in post-order DFS.
            // Prepend a helper import so sta.js/assert.js run in global scope first.
            const helperName = '__t262_harness_globals.js';
            const helperPath = path.join(outDir, helperName);
            if (!fs.existsSync(helperPath)) {
                fs.writeFileSync(helperPath, makeModuleGlobalsLoaderSource(globalPreludeSource), 'utf8');
                copiedFixtures.push(helperPath);
            }
            code = {
                ...code,
                contents: `import "./${helperName}";\n` + code.contents,
            };
        }
    }
    try {
        const result = await evaluate.call(this, code, ...rest);
        result.exitStatus = this.exitStatus;
        return result;
    } finally {
        for (const destPath of copiedFixtures) {
            try { fs.unlinkSync(destPath); } catch (_) {}
        }
    }
};

// The agent pool shares one --temp-dir across all agents, and eshost writes
// each scenario's sources (test file + fixtures/modules) into it under
// deterministic relative names. Concurrent agents running different tests
// whose sources share a relative path overwrite and unlink each other's
// in-use files, which flipped ~79 scenarios run-to-run at --jobs=8
// (measured in doc/c1-triage.md). Give every agent its own subdirectory of
// the per-run temp dir; run.py still removes the whole tree afterwards.
const eshost = require('eshost');
const createAgent = eshost.createAgent;
let agentSequence = 0;
eshost.createAgent = function(type, options) {
    if (options && options.out) {
        const out = path.join(options.out, `agent-${agentSequence++}`);
        fs.mkdirSync(out, { recursive: true });
        options = { ...options, out };
    }
    return createAgent(type, options);
};

const origNormalizeResult = ChakraAgent.prototype.normalizeResult;
ChakraAgent.prototype.normalizeResult = function(result) {
    if (typeof origNormalizeResult === 'function') {
        result = origNormalizeResult.call(this, result);
    }
    if (!result || typeof result !== 'object') {
        return result;
    }
    return {
        ...result,
        stdout: typeof result.stdout === 'string' ? result.stdout.replace(/\r\n/g, '\n') : result.stdout,
        stderr: typeof result.stderr === 'string' ? result.stderr.replace(/\r\n/g, '\n') : result.stderr,
    };
};

const validatorPath = require.resolve('test262-harness/lib/validator');
const validate = require(validatorPath);
require.cache[validatorPath].exports = function(test) {
    const status = test.rawResult.exitStatus || {};
    if (status.signal || (status.code != null && status.code !== 0)) {
        return { pass: false, message: `Host exited abnormally: ${JSON.stringify(status)}` };
    }
    return validate(test);
};

require('test262-harness/bin/run');

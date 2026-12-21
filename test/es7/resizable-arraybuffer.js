//-------------------------------------------------------------------------------------------------------
// Copyright (C) Microsoft. All rights reserved.
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
// ES2024/ES2025 resizable ArrayBuffer core and transfer
// (doc/c2-s8-resizable.md). TypedArray length tracking, immutable buffers and
// Float16Array are deliberately out of scope.

WScript.LoadScriptFile("..\\UnitTestFramework\\UnitTestFramework.js");

function assertBytes(arrayBuffer, expected, message) {
    var actual = Array.prototype.slice.call(new Uint8Array(arrayBuffer));
    assert.areEqual(expected.length, actual.length, (message || "bytes") + ": length");
    for (var i = 0; i < expected.length; i++) {
        assert.areEqual(expected[i], actual[i], (message || "bytes") + "[" + i + "]");
    }
}

function fill(arrayBuffer, values) {
    var view = new Uint8Array(arrayBuffer);
    for (var i = 0; i < values.length; i++) {
        view[i] = values[i];
    }
}

function expectThrowsValue(testFunction, expected, message) {
    var caught = {};
    try {
        testFunction();
    } catch (e) {
        caught = e;
    }
    assert.strictEqual(expected, caught, message);
}

var tests = [
    {
        name: "ArrayBuffer construction and maxByteLength options",
        body() {
            var empty = new ArrayBuffer();
            assert.areEqual(0, empty.byteLength);
            assert.areEqual(0, empty.maxByteLength);
            assert.isFalse(empty.resizable);

            var fixed = new ArrayBuffer(8);
            assert.areEqual(8, fixed.byteLength);
            assert.areEqual(8, fixed.maxByteLength);
            assert.isFalse(fixed.resizable);

            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            assert.areEqual(4, rab.byteLength);
            assert.areEqual(8, rab.maxByteLength);
            assert.isTrue(rab.resizable);
            assertBytes(rab, [0, 0, 0, 0], "resizable initial contents");

            var zero = new ArrayBuffer(0, { maxByteLength: 0 });
            assert.areEqual(0, zero.byteLength);
            assert.areEqual(0, zero.maxByteLength);
            assert.isTrue(zero.resizable);

            var equal = new ArrayBuffer(4, { maxByteLength: 4 });
            assert.isTrue(equal.resizable);
            assert.areEqual(4, equal.maxByteLength);

            // Non-object options and an undefined maxByteLength produce a fixed buffer.
            [null, true, Symbol("s"), "8", 9, undefined].forEach(function (options) {
                var buffer = new ArrayBuffer(0, options);
                assert.isFalse(buffer.resizable);
                assert.areEqual(0, buffer.maxByteLength);
            });
            var absent = new ArrayBuffer(0, {});
            assert.isFalse(absent.resizable);
            var undefinedMax = new ArrayBuffer(0, { maxByteLength: undefined });
            assert.isFalse(undefinedMax.resizable);

            assert.throws(function () { new ArrayBuffer(1, { maxByteLength: 0 }); }, RangeError);
            assert.throws(function () { new ArrayBuffer(0, { maxByteLength: -1 }); }, RangeError);
            assert.throws(function () { new ArrayBuffer(0, { maxByteLength: Math.pow(2, 53) }); }, RangeError);
            assert.throws(function () { new ArrayBuffer(0, { maxByteLength: Math.pow(2, 53) - 1 }); }, RangeError);
            assert.throws(function () { new ArrayBuffer(0, { maxByteLength: 7 * Math.pow(2, 50) }); }, RangeError);
        }
    },
    {
        name: "ArrayBuffer construction coercion and ordering",
        body() {
            var log = [];
            var length = { valueOf: function () { log.push("length"); return 4; } };
            var options = { get maxByteLength() { log.push("get max"); return "8"; } };
            var buffer = new ArrayBuffer(length, options);
            assert.areEqual(4, buffer.byteLength);
            assert.areEqual(8, buffer.maxByteLength);
            assert.isTrue(buffer.resizable);
            assert.areEqual("length,get max", log.join(","));

            log = [];
            var badMax = {
                valueOf: function () { log.push("valueOf"); return {}; },
                toString: function () { log.push("toString"); return {}; }
            };
            assert.throws(function () { new ArrayBuffer(0, { maxByteLength: badMax }); }, TypeError);
            assert.areEqual("valueOf,toString", log.join(","));

            var poison = new Error("poisoned");
            assert.throws(function () {
                new ArrayBuffer(0, { get maxByteLength() { throw poison; } });
            }, Error, "maxByteLength getter abrupt completion");

            // byteLength/maxByteLength validation precedes OrdinaryCreateFromConstructor.
            var caught;
            try {
                new ArrayBuffer(10, { maxByteLength: 0 });
            } catch (e) {
                caught = e;
            }
            assert.isTrue(caught instanceof RangeError, "maxByteLength < length throws RangeError");

            caught = null;
            try {
                Reflect.construct(ArrayBuffer, [10, { maxByteLength: 0 }], function () { });
            } catch (e) {
                caught = e;
            }
            assert.isTrue(caught instanceof RangeError, "maxByteLength < length throws RangeError through Reflect.construct");
        }
    },
    {
        name: "maxByteLength and resizable accessors",
        body() {
            var maxDescriptor = Object.getOwnPropertyDescriptor(ArrayBuffer.prototype, "maxByteLength");
            assert.strictEqual("function", typeof maxDescriptor.get);
            assert.strictEqual(undefined, maxDescriptor.set);
            assert.isFalse(maxDescriptor.enumerable);
            assert.isTrue(maxDescriptor.configurable);
            assert.strictEqual("get maxByteLength", maxDescriptor.get.name);
            assert.strictEqual(0, maxDescriptor.get.length);

            var resizableDescriptor = Object.getOwnPropertyDescriptor(ArrayBuffer.prototype, "resizable");
            assert.strictEqual("function", typeof resizableDescriptor.get);
            assert.strictEqual(undefined, resizableDescriptor.set);
            assert.isFalse(resizableDescriptor.enumerable);
            assert.isTrue(resizableDescriptor.configurable);
            assert.strictEqual("get resizable", resizableDescriptor.get.name);
            assert.strictEqual(0, resizableDescriptor.get.length);

            assert.throws(function () { ArrayBuffer.prototype.maxByteLength; }, TypeError);
            assert.throws(function () { maxDescriptor.get(); }, TypeError);
            assert.throws(function () { ArrayBuffer.prototype.resizable; }, TypeError);
            assert.throws(function () { resizableDescriptor.get(); }, TypeError);
            assert.throws(function () { maxDescriptor.get.call({}); }, TypeError);
            assert.throws(function () { resizableDescriptor.get.call({}); }, TypeError);
            assert.throws(function () { maxDescriptor.get.call("ArrayBuffer"); }, TypeError);

            if (typeof SharedArrayBuffer !== "undefined") {
                var sab = new SharedArrayBuffer(4);
                assert.throws(function () { maxDescriptor.get.call(sab); }, TypeError);
                assert.throws(function () { resizableDescriptor.get.call(sab); }, TypeError);
            }

            var detachedDescriptor = Object.getOwnPropertyDescriptor(ArrayBuffer.prototype, "detached");
            assert.strictEqual("function", typeof detachedDescriptor.get);
            assert.strictEqual(undefined, detachedDescriptor.set);
            assert.strictEqual("get detached", detachedDescriptor.get.name);
            assert.isFalse(detachedDescriptor.enumerable);
            assert.isTrue(detachedDescriptor.configurable);

            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            rab.resize(2);
            assert.areEqual(8, rab.maxByteLength);
            assert.isTrue(rab.resizable);
            assert.isFalse(rab.detached);

            var fixed = new ArrayBuffer(4);
            assert.throws(function () { fixed.resize(2); }, TypeError);
            assert.areEqual(4, fixed.byteLength);

            var detached = new ArrayBuffer(1, { maxByteLength: 1 });
            detached.transfer();
            assert.isTrue(detached.detached);
            assert.isTrue(detached.resizable);
            assert.areEqual(0, detached.maxByteLength);
            assert.areEqual(0, detached.byteLength);
        }
    },
    {
        name: "ArrayBuffer.prototype.resize grow, shrink, zero-fill and detach",
        body() {
            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            var view = new Uint8Array(rab);
            view[0] = 1;
            view[1] = 2;
            view[2] = 3;
            view[3] = 4;

            assert.isUndefined(rab.resize(6));
            assert.areEqual(6, rab.byteLength);
            assert.areEqual(8, rab.maxByteLength);
            assertBytes(rab, [1, 2, 3, 4, 0, 0], "grow zero-fill");

            rab.resize(2);
            assert.areEqual(2, rab.byteLength);
            assertBytes(rab, [1, 2], "shrink");

            rab.resize(8);
            assertBytes(rab, [1, 2, 0, 0, 0, 0, 0, 0], "shrink then grow zero-fill");

            rab.resize(8);
            assert.areEqual(8, rab.byteLength);
            rab.resize(0);
            assert.areEqual(0, rab.byteLength);
            rab.resize();
            assert.areEqual(0, rab.byteLength);

            rab.resize(2.9);
            assert.areEqual(2, rab.byteLength);
            rab.resize(NaN);
            assert.areEqual(0, rab.byteLength);
            rab.resize(null);
            assert.areEqual(0, rab.byteLength);

            assert.throws(function () { rab.resize(-1); }, RangeError);
            assert.throws(function () { rab.resize(9); }, RangeError);
            assert.throws(function () { rab.resize(Infinity); }, RangeError);
            assert.throws(function () { rab.resize(Symbol("length")); }, TypeError);
            assert.areEqual(0, rab.byteLength);

            // A resize is not a detach; slice and views keep working within bounds.
            rab.resize(4);
            fill(rab, [5, 6, 7, 8]);
            var copy = rab.slice(1, 3);
            assertBytes(copy, [6, 7], "slice after resize");
            assert.isFalse(copy.resizable);
            assert.areEqual(2, copy.byteLength);

            // Detach during length coercion is observed before the detached TypeError.
            var log = [];
            var detachedDuringCoercion = new ArrayBuffer(4, { maxByteLength: 8 });
            assert.throws(function () {
                detachedDuringCoercion.resize({ valueOf: function () {
                    log.push("valueOf");
                    ArrayBuffer.prototype.transfer.call(detachedDuringCoercion);
                    return 2;
                } });
            }, TypeError);
            assert.areEqual("valueOf", log.join(","));
            assert.areEqual(0, detachedDuringCoercion.byteLength);
            assert.isTrue(detachedDuringCoercion.resizable);

            // Already-detached buffers still coerce, then throw TypeError.
            log = [];
            assert.throws(function () {
                detachedDuringCoercion.resize({ valueOf: function () { log.push("valueOf"); return 1; } });
            }, TypeError);
            assert.areEqual("valueOf", log.join(","));
        }
    },
    {
        name: "ArrayBuffer.prototype.transfer copies, detaches and preserves resizability",
        body() {
            var fixed = new ArrayBuffer(4);
            fill(fixed, [1, 2, 3, 4]);
            var dest = fixed.transfer(5);
            assert.areEqual(0, fixed.byteLength);
            assert.isTrue(fixed.resizable === false);
            assert.throws(function () { fixed.slice(); }, TypeError);
            assert.isFalse(dest.resizable);
            assert.areEqual(5, dest.byteLength);
            assert.areEqual(5, dest.maxByteLength);
            assertBytes(dest, [1, 2, 3, 4, 0], "fixed transfer grow");

            var same = new ArrayBuffer(3);
            fill(same, [7, 8, 9]);
            var sameDest = same.transfer();
            assert.areEqual(3, sameDest.byteLength);
            assertBytes(sameDest, [7, 8, 9], "transfer default length");

            var smaller = new ArrayBuffer(4);
            fill(smaller, [1, 2, 3, 4]);
            assertBytes(smaller.transfer(2), [1, 2], "transfer shrink");
            var zero = new ArrayBuffer(4);
            fill(zero, [1, 2, 3, 4]);
            assertBytes(zero.transfer(0), [], "transfer zero");

            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(rab, [1, 2, 3, 4]);
            var rabDest = rab.transfer(6);
            assert.areEqual(0, rab.byteLength);
            assert.throws(function () { rab.slice(); }, TypeError);
            assert.isTrue(rab.resizable);
            assert.isTrue(rabDest.resizable);
            assert.areEqual(6, rabDest.byteLength);
            assert.areEqual(8, rabDest.maxByteLength);
            assertBytes(rabDest, [1, 2, 3, 4, 0, 0], "resizable transfer grow");
            rabDest.resize(8);
            assertBytes(rabDest, [1, 2, 3, 4, 0, 0, 0, 0], "transferred buffer stays resizable");

            var rabSame = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(rabSame, [1, 2, 3, 4]);
            var rabSameDest = rabSame.transfer();
            assert.areEqual(4, rabSameDest.byteLength);
            assert.areEqual(8, rabSameDest.maxByteLength);
            assertBytes(rabSameDest, [1, 2, 3, 4], "resizable transfer default");

            var overflow = new ArrayBuffer(4, { maxByteLength: 8 });
            assert.throws(function () { overflow.transfer(9); }, RangeError);
            assert.areEqual(4, overflow.byteLength, "failed transfer leaves the source attached");

            var log = [];
            var badLength = {
                valueOf: function () { log.push("valueOf"); return {}; },
                toString: function () { log.push("toString"); return {}; }
            };
            assert.throws(function () { new ArrayBuffer(0).transfer(badLength); }, TypeError);
            assert.areEqual("valueOf,toString", log.join(","));

            var detached = new ArrayBuffer(1);
            ArrayBuffer.prototype.transfer.call(detached);
            assert.throws(function () { detached.transfer(); }, TypeError);
            assert.throws(function () { ArrayBuffer.prototype.transfer.call({}); }, TypeError);
            assert.throws(function () { ArrayBuffer.prototype.transfer.call("ArrayBuffer"); }, TypeError);
        }
    },
    {
        name: "ArrayBuffer.prototype.transferToFixedLength always returns a fixed buffer",
        body() {
            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(rab, [1, 2, 3, 4]);
            var dest = rab.transferToFixedLength(6);
            assert.areEqual(0, rab.byteLength);
            assert.throws(function () { rab.slice(); }, TypeError);
            assert.isFalse(dest.resizable);
            assert.areEqual(6, dest.byteLength);
            assert.areEqual(6, dest.maxByteLength);
            assertBytes(dest, [1, 2, 3, 4, 0, 0], "transferToFixedLength grow");

            var same = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(same, [1, 2, 3, 4]);
            var sameDest = same.transferToFixedLength();
            assert.isFalse(sameDest.resizable);
            assert.areEqual(4, sameDest.byteLength);
            assert.areEqual(4, sameDest.maxByteLength);
            assertBytes(sameDest, [1, 2, 3, 4], "transferToFixedLength default");

            var smaller = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(smaller, [1, 2, 3, 4]);
            var smallerDest = smaller.transferToFixedLength(2);
            assert.isFalse(smallerDest.resizable);
            assertBytes(smallerDest, [1, 2], "transferToFixedLength shrink");

            var largerThanMax = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(largerThanMax, [1, 2, 3, 4]);
            var largerDest = largerThanMax.transferToFixedLength(10);
            assert.areEqual(10, largerDest.byteLength);
            assertBytes(largerDest, [1, 2, 3, 4, 0, 0, 0, 0, 0, 0], "transferToFixedLength beyond max");

            var overflow = new ArrayBuffer(4);
            assert.throws(function () { overflow.transferToFixedLength(-1); }, RangeError);
            assert.areEqual(4, overflow.byteLength);
            assert.throws(function () { ArrayBuffer.prototype.transferToFixedLength.call({}); }, TypeError);
            var detached = new ArrayBuffer(1);
            detached.transferToFixedLength();
            assert.throws(function () { detached.transferToFixedLength(); }, TypeError);
        }
    },
    {
        name: "transfer coercion order and failed-transfer data integrity",
        body() {
            function makeDetached() {
                var buffer = new ArrayBuffer(1);
                buffer.transfer();
                return buffer;
            }

            var thrown = new Error("coercion");
            var detached = makeDetached();
            expectThrowsValue(function () {
                detached.transfer({ valueOf: function () { throw thrown; } });
            }, thrown, "transfer propagates newLength coercion errors before the detached check");

            detached = makeDetached();
            expectThrowsValue(function () {
                detached.transferToFixedLength({ valueOf: function () { throw thrown; } });
            }, thrown, "transferToFixedLength propagates newLength coercion errors before the detached check");

            ["transfer", "transferToFixedLength"].forEach(function (name) {
                var log = [];
                var buffer = makeDetached();
                assert.throws(function () {
                    buffer[name]({ valueOf: function () { log.push(name + ":valueOf"); return 1; } });
                }, TypeError, name + " checks detachment after coercion");
                assert.areEqual(name + ":valueOf", log.join(","), name + " coercion ran while detached");

                assert.throws(function () { makeDetached()[name](); }, TypeError, name + " no-argument detached");
                assert.throws(function () { makeDetached()[name](-1); }, RangeError, name + " detached negative length is a ToIndex RangeError");
                assert.throws(function () { makeDetached()[name](Math.pow(2, 53)); }, RangeError, name + " detached 2^53 is a ToIndex RangeError");
                assert.throws(function () { makeDetached()[name](0x7FFFFFFF); }, TypeError, name + " detached engine-limit length remains detached TypeError");
                assert.throws(function () { makeDetached()[name](Math.pow(2, 32)); }, TypeError, name + " detached over-engine-limit length remains detached TypeError");

                var caught;
                try {
                    makeDetached()[name]({ valueOf: function () { return 1; } });
                } catch (e) {
                    caught = e;
                }
                assert.isTrue(caught instanceof TypeError, name + " detached TypeError type");
                assert.isTrue(String(caught.message).indexOf(name) >= 0, name + " detached error names the method");

                log = [];
                buffer = makeDetached();
                assert.throws(function () {
                    buffer[name]({ valueOf: function () { log.push(name + ":valueOf"); return -1; } });
                }, RangeError);
                assert.areEqual(name + ":valueOf", log.join(","), name + " negative coercion still runs");

                assert.throws(function () { var b = new ArrayBuffer(4); b[name](-1); }, RangeError, name + " attached negative");
                assert.throws(function () { var b = new ArrayBuffer(4); b[name](Math.pow(2, 53)); }, RangeError, name + " attached 2^53");
                assert.throws(function () { var b = new ArrayBuffer(4); b[name](Math.pow(2, 32)); }, RangeError, name + " attached engine-limit");

                var nanSource = new ArrayBuffer(4);
                fill(nanSource, [1, 2, 3, 4]);
                var nanDest = nanSource[name](NaN);
                assert.areEqual(0, nanDest.byteLength, name + " NaN coerces to zero");
                assert.areEqual(0, nanSource.byteLength, name + " NaN transfer detaches source");

                var fractionalSource = new ArrayBuffer(4);
                fill(fractionalSource, [1, 2, 3, 4]);
                var fractionalDest = fractionalSource[name](2.9);
                assert.areEqual(2, fractionalDest.byteLength, name + " fractional length truncates");
                assertBytes(fractionalDest, [1, 2], name + " fractional transfer data");
            });

            var source = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(source, [1, 2, 3, 4]);
            assert.throws(function () { source.transfer(9); }, RangeError);
            assert.areEqual(4, source.byteLength, "failed transfer length");
            assertBytes(source, [1, 2, 3, 4], "failed transfer preserves source data");
            assert.throws(function () { source.transferToFixedLength(-1); }, RangeError);
            assert.areEqual(4, source.byteLength, "failed transferToFixedLength length");
            assertBytes(source, [1, 2, 3, 4], "failed transferToFixedLength preserves source data");
            assert.throws(function () { source.transfer(Symbol("length")); }, TypeError);
            assertBytes(source, [1, 2, 3, 4], "failed symbol-coercion transfer preserves source data");
        }
    },
    {
        name: "resizable slice revalidates the current source length",
        body() {
            var source = new ArrayBuffer(8, { maxByteLength: 16 });
            fill(source, [0, 1, 2, 3, 4, 5, 6, 7]);
            var dest = source.slice({ valueOf: function () { source.resize(4); return 2; } }, 6);
            assert.areEqual(4, dest.byteLength);
            assertBytes(dest, [2, 3, 0, 0], "slice start coercion shrink");

            source = new ArrayBuffer(8, { maxByteLength: 16 });
            fill(source, [0, 1, 2, 3, 4, 5, 6, 7]);
            dest = source.slice(1, { valueOf: function () { source.resize(3); return 6; } });
            assert.areEqual(5, dest.byteLength);
            assertBytes(dest, [1, 2, 0, 0, 0], "slice end coercion shrink");

            source = new ArrayBuffer(8, { maxByteLength: 16 });
            fill(source, [0, 1, 2, 3, 4, 5, 6, 7]);
            function Species(length) {
                source.resize(3);
                return new ArrayBuffer(length);
            }
            Species[Symbol.species] = Species;
            source.constructor = Species;
            dest = source.slice(2, 7);
            assert.areEqual(5, dest.byteLength);
            assertBytes(dest, [2, 0, 0, 0, 0], "slice species shrink");

            source = new ArrayBuffer(8, { maxByteLength: 16 });
            fill(source, [0, 1, 2, 3, 4, 5, 6, 7]);
            function PrefilledSpecies(length) {
                var buffer = new ArrayBuffer(length);
                new Uint8Array(buffer).fill(0xAA);
                return buffer;
            }
            PrefilledSpecies[Symbol.species] = PrefilledSpecies;
            source.constructor = PrefilledSpecies;
            dest = source.slice({ valueOf: function () { source.resize(3); return 2; } }, 7);
            assert.areEqual(5, dest.byteLength);
            assertBytes(dest, [2, 0xAA, 0xAA, 0xAA, 0xAA], "slice leaves species destination bytes beyond copy intact");

            source = new ArrayBuffer(8, { maxByteLength: 16 });
            fill(source, [0, 1, 2, 3, 4, 5, 6, 7]);
            dest = source.slice();
            assertBytes(dest, [0, 1, 2, 3, 4, 5, 6, 7], "slice fixed full copy");
        }
    },
    {
        name: "DataView revalidation and auto-length tracking",
        body() {
            var buffer = new ArrayBuffer(8, { maxByteLength: 16 });
            assert.throws(function () {
                new DataView(buffer, 2, { valueOf: function () { buffer.resize(4); return 4; } });
            }, RangeError, "DataView constructor revalidates after byteLength coercion");
            assert.areEqual(4, buffer.byteLength, "constructor did not detach/resize the buffer");

            buffer = new ArrayBuffer(8, { maxByteLength: 16 });
            assert.throws(function () {
                new DataView(buffer, { valueOf: function () { buffer.resize(4); return 6; } });
            }, RangeError, "DataView constructor revalidates offset after coercion");

            buffer = new ArrayBuffer(4, { maxByteLength: 5 });
            var auto = new DataView(buffer, 1);
            assert.areEqual(1, auto.byteOffset);
            assert.areEqual(3, auto.byteLength);
            buffer.resize(5);
            assert.areEqual(4, auto.byteLength, "auto DataView byteLength grows");
            buffer.resize(3);
            assert.areEqual(2, auto.byteLength, "auto DataView byteLength shrinks");
            buffer.resize(1);
            assert.areEqual(0, auto.byteLength, "auto DataView boundary");
            assert.areEqual(1, auto.byteOffset, "auto DataView byteOffset boundary");
            buffer.resize(0);
            assert.throws(function () { auto.byteLength; }, TypeError, "auto DataView byteLength OOB");
            assert.throws(function () { auto.byteOffset; }, TypeError, "auto DataView byteOffset OOB");
            assert.throws(function () { auto.getUint8(0); }, TypeError, "auto DataView access OOB");

            buffer = new ArrayBuffer(4, { maxByteLength: 5 });
            var fixed = new DataView(buffer, 1, 2);
            buffer.resize(3);
            assert.areEqual(2, fixed.byteLength, "fixed DataView fits after shrink");
            assert.areEqual(1, fixed.byteOffset);
            buffer.resize(2);
            assert.throws(function () { fixed.byteLength; }, TypeError, "fixed DataView byteLength OOB");
            assert.throws(function () { fixed.byteOffset; }, TypeError, "fixed DataView byteOffset OOB");
            assert.throws(function () { fixed.getUint8(0); }, TypeError, "fixed DataView access OOB");

            function singleReadTarget(action) {
                var state = { reads: 0 };
                var target = function () { }.bind(null);
                Object.defineProperty(target, "prototype", {
                    get: function () {
                        state.reads++;
                        return action();
                    }
                });
                return { target: target, state: state };
            }

            buffer = new ArrayBuffer(8, { maxByteLength: 16 });
            var detachOnRead = singleReadTarget(function () {
                buffer.transfer();
                return {};
            });
            assert.throws(function () {
                Reflect.construct(DataView, [buffer, 0, 4], detachOnRead.target);
            }, TypeError, "DataView revalidates detach from the final prototype read");
            assert.areEqual(1, detachOnRead.state.reads, "newTarget.prototype is read once");

            buffer = new ArrayBuffer(8, { maxByteLength: 16 });
            var shrinkOnRead = singleReadTarget(function () {
                buffer.resize(2);
                return {};
            });
            assert.throws(function () {
                Reflect.construct(DataView, [buffer, 0, 4], shrinkOnRead.target);
            }, RangeError, "DataView revalidates shrink from the final prototype read");
            assert.areEqual(1, shrinkOnRead.state.reads, "newTarget.prototype is read once");

            buffer = new ArrayBuffer(1);
            var detached = new DataView(buffer);
            buffer.transfer();
            assert.throws(function () { detached.byteLength; }, TypeError, "detached DataView byteLength");
            assert.throws(function () { detached.byteOffset; }, TypeError, "detached DataView byteOffset");
        }
    },
    {
        name: "max-0 buffers, source views and GC during transfer",
        body() {
            var zero = new ArrayBuffer(0, { maxByteLength: 0 });
            assert.isTrue(zero.resizable);
            assert.areEqual(0, zero.maxByteLength);
            assert.isUndefined(zero.resize(0));
            assert.throws(function () { zero.resize(1); }, RangeError);
            var zeroDest = zero.transfer();
            assert.isTrue(zeroDest.resizable);
            assert.areEqual(0, zeroDest.byteLength);
            assert.areEqual(0, zeroDest.maxByteLength);
            assert.isTrue(zero.detached);

            var zeroFixedSource = new ArrayBuffer(0, { maxByteLength: 0 });
            var zeroFixed = zeroFixedSource.transferToFixedLength();
            assert.isFalse(zeroFixed.resizable);
            assert.areEqual(0, zeroFixed.byteLength);
            assert.areEqual(0, zeroFixed.maxByteLength);
            assert.isTrue(zeroFixedSource.detached);

            var source = new ArrayBuffer(4, { maxByteLength: 8 });
            fill(source, [1, 2, 3, 4]);
            var typed = new Uint8Array(source);
            var view = new DataView(source, 0, 4);
            if (typeof CollectGarbage === "function") {
                CollectGarbage();
            }
            var dest = source.transfer(6);
            if (typeof CollectGarbage === "function") {
                CollectGarbage();
            }
            assert.isTrue(source.detached);
            assert.areEqual(0, typed.length, "typed array length cleared on transfer detach");
            assert.areEqual(0, typed.byteLength);
            assert.throws(function () { view.byteLength; }, TypeError, "DataView detached after transfer");
            assert.throws(function () { view.getUint8(0); }, TypeError, "DataView access detached after transfer");
            assertBytes(dest, [1, 2, 3, 4, 0, 0], "source views did not disturb transfer copy");
        }
    },
    {
        name: "Existing fixed-length ArrayBuffer, DataView and TypedArray behavior",
        body() {
            var buffer = new ArrayBuffer(8);
            var view = new Uint8Array(buffer);
            view[0] = 42;
            assert.areEqual(8, buffer.byteLength);
            assert.areEqual(8, buffer.maxByteLength);
            assert.isFalse(buffer.resizable);
            assert.areEqual(42, view[0]);

            var copy = buffer.slice(0, 4);
            assert.areEqual(4, copy.byteLength);
            assert.isFalse(copy.resizable);
            assert.areEqual(42, new Uint8Array(copy)[0]);

            var dv = new DataView(buffer, 1, 4);
            dv.setUint8(0, 7);
            assert.areEqual(7, dv.getUint8(0));
            assert.areEqual(1, dv.byteOffset);
            assert.areEqual(4, dv.byteLength);

            var rab = new ArrayBuffer(8, { maxByteLength: 16 });
            var dv2 = new DataView(rab);
            assert.areEqual(8, dv2.byteLength);
            rab.resize(16);
            assert.areEqual(16, dv2.byteLength, "auto DataView tracks grow");
            assert.areEqual(0, dv2.getUint8(0), "DataView readable after grow");
            rab.resize(4);
            assert.areEqual(4, dv2.byteLength, "auto DataView tracks shrink");
            assert.areEqual(0, dv2.getUint8(0), "DataView readable after in-bounds shrink");
            rab.resize(0);
            assert.areEqual(0, dv2.byteLength, "auto DataView zero-length at zero");
            assert.areEqual(0, dv2.byteOffset, "auto DataView offset remains zero");
            assert.throws(function () { dv2.getUint8(0); }, RangeError, "auto DataView read beyond zero length");
            assert.throws(function () { dv2.setUint8(0, 1); }, RangeError, "auto DataView write beyond zero length");

            var rab2 = new ArrayBuffer(4, { maxByteLength: 8 });
            var fixedView = new Uint8Array(rab2, 0, 4);
            fixedView[0] = 9;
            rab2.resize(8);
            assert.areEqual(4, fixedView.length, "TypedArray length remains fixed (residual)");
            assert.areEqual(9, fixedView[0]);
        }
    },
    {
        name: "Resize, transfer and transferToFixedLength descriptors",
        body() {
            ["resize", "transfer", "transferToFixedLength"].forEach(function (name) {
                var descriptor = Object.getOwnPropertyDescriptor(ArrayBuffer.prototype, name);
                assert.isTrue(descriptor.writable, name + " writable");
                assert.isFalse(descriptor.enumerable, name + " enumerable");
                assert.isTrue(descriptor.configurable, name + " configurable");
                assert.strictEqual(name, ArrayBuffer.prototype[name].name);
                assert.strictEqual(name === "resize" ? 1 : 0, ArrayBuffer.prototype[name].length);
                assert.isTrue(Object.isExtensible(ArrayBuffer.prototype[name]));
                assert.throws(function () { new ArrayBuffer.prototype[name](); }, TypeError);
            });
        }
    },
    {
        name: "Object.freeze/seal/preventExtensions on TypedArrays (SetIntegrityLevel)",
        body() {
            // Any view over a resizable buffer can regain integer-indexed
            // properties when the buffer grows: [[PreventExtensions]] reports
            // false, so all three Object.* integrity entry points throw.
            [function (rab) { return new Uint8Array(rab, 0, 4); },
             function (rab) { return new Uint8Array(rab, 2, 2); },
             function (rab) { return new Uint8Array(rab); },
             function (rab) { return new Uint8Array(rab, 2); },
             function (rab) { return new Uint8Array(rab, 0, 0); },
             function (rab) { return new Uint8Array(rab, 2, 0); }].forEach(function (view) {
                var rab = new ArrayBuffer(4, { maxByteLength: 8 });
                var ta = view(rab);
                assert.throws(function () { Object.preventExtensions(ta); }, TypeError, "preventExtensions resizable " + ta.byteOffset + "/" + ta.length);
                assert.throws(function () { Object.seal(ta); }, TypeError, "seal resizable " + ta.byteOffset + "/" + ta.length);
                assert.throws(function () { Object.freeze(ta); }, TypeError, "freeze resizable " + ta.byteOffset + "/" + ta.length);
                assert.isFalse(Reflect.preventExtensions(ta), "Reflect.preventExtensions reports false for " + ta.byteOffset + "/" + ta.length);
                assert.isTrue(Object.isExtensible(ta), "resizable view stays extensible");
            });

            // A zeroed length-tracking view over a resized-to-zero buffer is
            // still resizable-backed and also rejected.
            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            var tracking = new Uint8Array(rab);
            rab.resize(0);
            assert.throws(function () { Object.freeze(tracking); }, TypeError, "freeze zero-length tracking");
            assert.throws(function () { Object.seal(tracking); }, TypeError, "seal zero-length tracking");

            // Views over ordinary fixed buffers have configurable:true
            // integer indices: non-empty views reject seal/freeze, while
            // preventExtensions and zero-length views succeed.
            var plain = new Uint8Array(4);
            assert.doesNotThrow(function () { Object.preventExtensions(plain); }, "preventExtensions plain");
            assert.throws(function () { Object.seal(plain); }, TypeError, "seal plain non-empty");
            assert.throws(function () { Object.freeze(new Uint8Array(4)); }, TypeError, "freeze plain non-empty");
            assert.doesNotThrow(function () { Object.freeze(new Uint8Array(0)); }, "freeze plain empty");
            assert.doesNotThrow(function () { Object.seal(new Uint8Array(0)); }, "seal plain empty");
        }
    },
    {
        name: "Array.prototype.join reads length before separator conversion",
        body() {
            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            var fixed = new Uint8Array(rab, 0, 4);
            var evilShrink = { toString: function () { rab.resize(2); return "."; } };
            assert.areEqual("...", Array.prototype.join.call(fixed, evilShrink), "fixed view shrinks OOB: captured length, empty elements");

            var rab2 = new ArrayBuffer(4, { maxByteLength: 8 });
            var fixed2 = new Uint8Array(rab2, 0, 4);
            var evilGrow = { toString: function () { rab2.resize(6); return "."; } };
            assert.areEqual("0.0.0.0", Array.prototype.join.call(fixed2, evilGrow), "fixed view grows: captured length");

            var rab3 = new ArrayBuffer(4, { maxByteLength: 8 });
            var tracking = new Uint8Array(rab3);
            var evilTrack = { toString: function () { rab3.resize(2); return "."; } };
            assert.areEqual("0.0..", Array.prototype.join.call(tracking, evilTrack), "tracking view shrinks: OOB elements empty");

            var arrayLike = { length: 3, 0: 1, 1: 2, 2: 3 };
            var evilLike = { toString: function () { arrayLike.length = 1; return "."; } };
            assert.areEqual("1.2.3", Array.prototype.join.call(arrayLike, evilLike), "array-like length captured before conversion");
        }
    },
    {
        name: "TypedArray constructor from a source over a resizable buffer",
        body() {
            var rab = new ArrayBuffer(4, { maxByteLength: 8 });
            var full = new Uint8Array(rab);
            for (var i = 0; i < 4; i++) full[i] = i + 1;
            var fixed = new Uint8Array(rab, 0, 4);
            var tracking = new Uint8Array(rab);
            var trackingWithOffset = new Uint8Array(rab, 2);

            rab.resize(3);
            assert.throws(function () { new Uint8Array(fixed); }, TypeError, "fixed source out of bounds");
            assert.areEqual(1, new Uint8Array(tracking)[0], "tracking source uses current length");
            assert.areEqual(3, new Uint8Array(tracking).length, "tracking source length");
            assert.areEqual(3, new Uint8Array(trackingWithOffset)[0], "offset tracking source");

            rab.resize(0);
            assert.throws(function () { new Uint8Array(fixed); }, TypeError, "fixed source still out of bounds at zero");
            assert.areEqual(0, new Uint8Array(tracking).length, "tracking source at zero");
            assert.throws(function () { new Uint8Array(trackingWithOffset); }, TypeError, "offset source out of bounds");

            rab.resize(6);
            assert.areEqual(4, new Uint8Array(fixed).length, "fixed source back in bounds");
            assert.areEqual(6, new Uint8Array(tracking).length, "tracking source regrown");
        }
    },
    {
        name: "resizable ArrayBuffer exposes zeroed bytes after construction and growth with a large max",
        body() {
            var max = 256 * 1024;
            // Dirty and release fixed buffers of the same capacity so the
            // resizable allocation can reuse non-zero pages from the allocator.
            (function () {
                for (var j = 0; j < 4; j++) {
                    var dirty = new Uint8Array(new ArrayBuffer(max));
                    for (var k = 0; k < max; k += 256) {
                        dirty[k] = 0xFF;
                    }
                }
            })();
            if (typeof CollectGarbage === "function") {
                CollectGarbage();
            }

            var rab = new ArrayBuffer(4, { maxByteLength: max });
            assertBytes(rab, [0, 0, 0, 0], "initial prefix with large max");
            var initial = new Uint8Array(rab);
            initial[0] = 0x5A;
            initial[3] = 0xA5;
            var fixedView = new Uint8Array(rab, 0, 4);
            assert.areEqual(0x5A, fixedView[0], "fixed view first byte");
            assert.areEqual(0xA5, fixedView[3], "fixed view last byte");
            assert.areEqual(0x5A, new DataView(rab).getUint8(0), "DataView first byte");
            assertBytes(rab.slice(0, 4), [0x5A, 0, 0, 0xA5], "slice initial prefix");

            var transferred = rab.transfer(6);
            assert.areEqual(0, rab.byteLength, "source detached after transfer");
            assertBytes(transferred, [0x5A, 0, 0, 0xA5, 0, 0], "transfer grows with zero fill");
            assert.areEqual(max, transferred.maxByteLength, "transfer keeps large max");
            transferred.resize(max);
            var full = new Uint8Array(transferred);
            assert.areEqual(0x5A, full[0], "initial byte preserved");
            assert.areEqual(0xA5, full[3], "initial tail byte preserved");
            for (var i = 6; i < max; i++) {
                if (full[i] !== 0) {
                    assert.areEqual(0, full[i], "grown tail byte " + i);
                    break;
                }
            }
            assert.areEqual(0, full[max - 1], "last grown byte zero");

            var zero = new ArrayBuffer(0, { maxByteLength: max });
            zero.resize(8);
            assertBytes(zero, [0, 0, 0, 0, 0, 0, 0, 0], "zero-length resizable grow zero fill");
            var maxed = new ArrayBuffer(max, { maxByteLength: max });
            assert.areEqual(0, new Uint8Array(maxed)[max - 1], "length-equals-max tail zero");
        }
    },
    {
        name: "resizable ArrayBuffer does not enter the asm.js virtual-buffer fast path",
        body() {
            function AsmModule(stdlib, foreign, buffer) {
                "use asm";
                var HEAP32 = new stdlib.Int32Array(buffer);
                function get(i) { i = i | 0; return HEAP32[i >> 2] | 0; }
                function set(i, v) { i = i | 0; v = v | 0; HEAP32[i >> 2] = v; }
                return { get: get, set: set };
            }
            var max = 128 * 1024;
            var rab = new ArrayBuffer(64 * 1024, { maxByteLength: max });
            var m = AsmModule(this, {}, rab);
            assert.areEqual(0, m.get(0), "initial in-bounds read");
            m.set(4, 42);
            assert.areEqual(42, m.get(4), "in-bounds store");
            assert.areEqual(0, m.get(70000), "out-of-bounds read is masked");
            m.set(70000, 99);
            assert.areEqual(0, m.get(70000), "out-of-bounds store is ignored before growth");
            rab.resize(max);
            assert.areEqual(0, m.get(70000), "grown tail is zero");
            m.set(70000, 99);
            assert.areEqual(99, m.get(70000), "grown tail is writable");
        }
    },
    {
        name: "immutable ArrayBuffer is rejected by asm.js linking and stays immutable",
        body() {
            function AsmModule(stdlib, foreign, buffer) {
                "use asm";
                var HEAP32 = new stdlib.Int32Array(buffer);
                function write(v) { v = v | 0; HEAP32[0] = v; }
                function read() { return HEAP32[0] | 0; }
                return { write: write, read: read };
            }
            var imm = new ArrayBuffer(64 * 1024).transferToImmutable();
            var m = AsmModule(this, {}, imm);
            assert.areEqual(0, m.read(), "initial immutable read");
            m.write(0x12345678);
            assert.areEqual(0, m.read(), "asm.js fallback write leaves immutable buffer zero");
            assert.areEqual(0, new Int32Array(imm)[0], "immutable buffer bytes unchanged");
        }
    }
];

testRunner.run(tests, { verbose: WScript.Arguments[0] != "summary" });

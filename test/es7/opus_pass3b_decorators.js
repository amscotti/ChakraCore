//-------------------------------------------------------------------------------------------------------
// Copyright (c) ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------

function assertEq(actual, expected, msg) {
    if (!Object.is(actual, expected)) {
        throw new Error(msg + ": expected " + String(expected) + ", got " + String(actual));
    }
}

function assertArrayEq(actual, expected, msg) {
    assertEq(actual.length, expected.length, msg + " (length)");
    for (let i = 0; i < expected.length; i++) {
        assertEq(actual[i], expected[i], msg + " [" + i + "]");
    }
}

function assertThrows(ErrCtor, fn, msg) {
    let threw = false;
    try {
        fn();
    } catch (e) {
        threw = true;
        if (!(e instanceof ErrCtor) && !(e && e.name === ErrCtor.name)) {
            throw new Error(msg + ": expected " + ErrCtor.name + ", got " + e);
        }
    }
    if (!threw) {
        throw new Error(msg + ": expected " + ErrCtor.name + " to be thrown");
    }
}

// 3B-2: Field & auto-accessor addInitializer timing + 4-group element decorator order.
(function test3B2FieldExtraInitsAndFourGroups() {
    const log = [];
    const check = (tag, getter) => (v, ctx) => {
        ctx.addInitializer(function () {
            log.push(tag + ":" + getter(this));
        });
    };

    class A {
        @check("x", o => o.x) x = 42;
        @check("y", o => o.x + "," + o.y) y = 84;
    }
    const a = new A();
    assertEq(a.x, 42, "A.x");
    assertEq(a.y, 84, "A.y");
    assertArrayEq(log, ["x:42", "y:42,84"], "instance field addInitializer runs after each field");

    log.length = 0;
    class B {
        @check("acc", o => o.x) accessor x = 99;
        @check("privAcc", o => o.#p) accessor #p = 77;
        @check("privFld", o => o.#pf) #pf = 55;
        getPriv() { return this.#p; }
        getPrivF() { return this.#pf; }
    }
    const b = new B();
    assertEq(b.x, 99, "B.x");
    assertEq(b.getPriv(), 77, "B.#p");
    assertEq(b.getPrivF(), 55, "B.#pf");
    assertArrayEq(log, ["acc:99", "privAcc:77", "privFld:55"], "auto-accessor & private addInitializer after init");

    log.length = 0;
    class S {
        @check("sx", o => o.sx) static sx = 7;
        static { log.push("block1:" + this.sx); }
        @check("sa", o => o.sa) static accessor sa = 13;
        static { log.push("block2:" + this.sa); }
    }
    assertArrayEq(log, ["sx:7", "block1:7", "sa:13", "block2:13"], "static field/accessor addInitializer interleaved with static blocks");

    // Derived class constructor super() interleaving with proto addInitializer & field addInitializer.
    log.length = 0;
    const protoInit = (tag) => (v, ctx) => {
        ctx.addInitializer(function () { log.push("proto:" + tag + ":" + this.df); });
    };
    class Base {}
    class Derived extends Base {
        @protoInit("m") m() {}
        @check("df", o => o.df) df = 123;
        constructor() {
            super();
            log.push("ctor:" + this.df);
        }
    }
    new Derived();
    assertArrayEq(log, ["proto:m:undefined", "df:123", "ctor:123"], "derived class proto vs field addInitializer order");

    // TC39 Stage 3 4-group application/installation order:
    // (1) static non-fields, (2) prototype non-fields, (3) static fields/accessors, (4) instance fields/accessors.
    const order = [];
    const track = tag => () => { order.push(tag); };
    class C {
        @track("inst-field-1") f1 = 1;
        @track("proto-method-1") m1() {}
        @track("static-field-1") static sf1 = 2;
        @track("static-method-1") static sm1() {}
        @track("inst-acc") accessor ia = 3;
        @track("proto-get") get g() { return 1; }
        @track("static-acc") static accessor sa = 4;
        @track("static-set") static set s(v) {}
        @track("inst-field-2") f2 = 5;
    }
    void C;
    assertArrayEq(
        order,
        [
            "static-method-1", "static-set",
            "proto-method-1", "proto-get",
            "static-field-1", "static-acc",
            "inst-field-1", "inst-acc", "inst-field-2"
        ],
        "Stage 3 4-group element decorator application order"
    );
})();

// 3B-3: IsConstructor check on class decorator return + fieldInits published before class decorator & static addInitializer.
(function test3B3ClassDecoratorConstructorAndEarlyNew() {
    assertThrows(TypeError, () => {
        @(() => () => {})
        class ArrowRet {}
        return ArrowRet;
    }, "arrow function return from class decorator");

    assertThrows(TypeError, () => {
        @(() => ({ m() {} }).m)
        class MethodRet {}
        return MethodRet;
    }, "concise method return from class decorator");

    assertThrows(TypeError, () => {
        @(() => Math.sin)
        class BuiltinNonCtorRet {}
        return BuiltinNonCtorRet;
    }, "non-constructor builtin return from class decorator");

    assertThrows(TypeError, () => {
        @(() => function* () {})
        class GenRet {}
        return GenRet;
    }, "generator function return from class decorator");

    assertThrows(TypeError, () => {
        @(() => async function () {})
        class AsyncRet {}
        return AsyncRet;
    }, "async function return from class decorator");

    // new cls() inside class decorator must run field initializers and field addInitializers!
    let earlyFromClassDec;
    const extraLog = [];
    const addTen = (v, ctx) => {
        ctx.addInitializer(function () { extraLog.push("extra:" + this.x); });
        return init => init + 10;
    };
    const addAccTen = (v, ctx) => {
        ctx.addInitializer(function () { extraLog.push("accExtra:" + this.acc); });
        return { init: v => v + 10 };
    };
    const instantiateInClassDec = (cls) => {
        earlyFromClassDec = new cls();
    };

    @instantiateInClassDec
    class C1 {
        @addTen x = 5;
        @addAccTen accessor acc = 20;
    }
    assertEq(earlyFromClassDec.x, 15, "early new cls() in class decorator ran field init");
    assertEq(earlyFromClassDec.acc, 30, "early new cls() in class decorator ran accessor init");
    assertArrayEq(extraLog, ["extra:15", "accExtra:30"], "early new cls() ran fieldExtraInits");

    // new this() inside static element addInitializer must also run instance field initializers!
    let earlyFromStaticAddInit;
    extraLog.length = 0;
    const staticInitNew = (v, ctx) => {
        ctx.addInitializer(function () {
            earlyFromStaticAddInit = new this();
        });
    };
    class C2 {
        @staticInitNew static m() {}
        @addTen x = 7;
    }
    assertEq(earlyFromStaticAddInit.x, 17, "new this() in static addInitializer ran field init");
    assertArrayEq(extraLog, ["extra:17"], "new this() in static addInitializer ran fieldExtraInits");
})();

// 3B-4: Class decorators parsed in strict mode + NamedEvaluation context.name.
(function test3B4StrictDecoratorsAndNamedEvaluation() {
    assertThrows(SyntaxError, () => {
        eval("@(010, d => d) class C1 {}");
    }, "legacy octal in class decorator expression must throw SyntaxError");

    assertThrows(SyntaxError, () => {
        eval("@((function (a, a) { return d => d; })()) class C2 {}");
    }, "duplicate parameter in class decorator expression must throw SyntaxError");

    assertThrows(SyntaxError, () => {
        eval("@(function () { with ({}) {} return d => d; }()) class C3 {}");
    }, "with statement in class decorator expression must throw SyntaxError");

    assertThrows(SyntaxError, () => {
        eval("@(d => { eval = 1; return d; }) class C4 {}");
    }, "assigning to eval in class decorator expression must throw SyntaxError");

    assertThrows(SyntaxError, () => {
        eval("@(010, d => d)\nclass C5 {}");
    }, "statement class decorator legacy octal must throw SyntaxError");

    let seenName = "UNSET";
    const capture = (v, ctx) => { seenName = ctx.name; };

    const MyClass = @capture class {};
    assertEq(seenName, "MyClass", "const MyClass = @capture class {} gets NamedEvaluation name");
    assertEq(MyClass.name, "MyClass", "MyClass.name");

    seenName = "UNSET";
    const MyExplicit = @capture class { constructor() {} };
    assertEq(seenName, "MyExplicit", "const MyExplicit = @capture class { constructor() {} } gets name");

    seenName = "UNSET";
    const WithStaticName = @capture class { static name() { return "method"; } };
    assertEq(seenName, "WithStaticName", "static name() method does not clobber context.name");
    assertEq(typeof WithStaticName.name, "function", "WithStaticName.name is still the static method");

    seenName = "UNSET";
    let assigned;
    assigned = @capture class {};
    assertEq(seenName, "assigned", "assigned = @capture class {} gets NamedEvaluation name");

    seenName = "UNSET";
    const obj = { prop: @capture class {} };
    assertEq(seenName, "prop", "object literal property NamedEvaluation");
    assertEq(obj.prop.name, "prop", "obj.prop.name");

    seenName = "UNSET";
    class Outer {
        fld = @capture class {};
    }
    new Outer();
    assertEq(seenName, "fld", "class field initializer NamedEvaluation");

    seenName = "UNSET";
    void (@capture class {});
    assertEq(seenName, undefined, "parenthesized (@capture class {}) has undefined context.name");

    seenName = "UNSET";
    const ParenAssigned = (@capture class {});
    void ParenAssigned;
    assertEq(seenName, undefined, "parenthesized const P = (@capture class {}) has undefined context.name");

    seenName = "UNSET";
    const holder = {};
    holder.p = @capture class {};
    assertEq(seenName, undefined, "property assignment holder.p = @capture class {} has undefined context.name");

    seenName = "UNSET";
    (assigned) = @capture class {};
    assertEq(seenName, undefined, "parenthesized LHS (assigned) = @capture class {} has undefined context.name");

    seenName = "UNSET";
    const orAssigned = false || @capture class {};
    void orAssigned;
    assertEq(seenName, undefined, "logical OR false || @capture class {} has undefined context.name");
})();

// 3B-8: Fresh context.access object per stacked decorator.
(function test3B8FreshAccessPerStackedDecorator() {
    let a1, a2;
    const d1 = (v, ctx) => { a1 = ctx.access; };
    const d2 = (v, ctx) => { a2 = ctx.access; ctx.access.leaked = 1; };
    class C {
        @d1 @d2 m() {}
    }
    void C;
    assertEq(a1 !== a2, true, "stacked decorators get distinct access objects");
    assertEq(a1.leaked, undefined, "mutation on d2 access does not leak to d1 access");
    assertEq(a2.leaked, 1, "mutation on d2 access stays on d2 access");
})();

// 3B-9: FormatAccessorFunctionName for descriptionless Symbol() vs Symbol("").
(function test3B9SymbolAutoAccessorNames() {
    const sNoDesc = Symbol();
    const sEmptyDesc = Symbol("");
    const sNamed = Symbol("tag");
    class C {
        accessor [sNoDesc] = 1;
        accessor [sEmptyDesc] = 2;
        accessor [sNamed] = 3;
    }
    const dNoDesc = Object.getOwnPropertyDescriptor(C.prototype, sNoDesc);
    assertEq(dNoDesc.get.name, "get ", "Symbol() getter name");
    assertEq(dNoDesc.set.name, "set ", "Symbol() setter name");

    const dEmptyDesc = Object.getOwnPropertyDescriptor(C.prototype, sEmptyDesc);
    assertEq(dEmptyDesc.get.name, "get []", "Symbol('') getter name");
    assertEq(dEmptyDesc.set.name, "set []", "Symbol('') setter name");

    const dNamed = Object.getOwnPropertyDescriptor(C.prototype, sNamed);
    assertEq(dNamed.get.name, "get [tag]", "Symbol('tag') getter name");
    assertEq(dNamed.set.name, "set [tag]", "Symbol('tag') setter name");
})();

print("PASS");

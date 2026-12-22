#include "root.h"
#include "headers-handwritten.h"
#include "NodeModuleModule.h"
#include "CodeGenerationFromStrings.h"
#include "BunCompiledModules.h"
#include "ModuleGraph.h"
#include "Path.h"
#include "WebCoreJSBuiltins.h"

#include <JavaScriptCore/JSCInlines.h>
#include <JavaScriptCore/VM.h>
#include <JavaScriptCore/JSString.h>
#include <JavaScriptCore/FunctionPrototype.h>
#include <JavaScriptCore/LazyPropertyInlines.h>
#include <JavaScriptCore/VMTrapsInlines.h>
#include <JavaScriptCore/CallData.h>
#include <JavaScriptCore/JSPromise.h>
#include <JavaScriptCore/JSBoundFunction.h>
#include <JavaScriptCore/JSModuleEnvironment.h>
#include <JavaScriptCore/JSModuleLoader.h>
#include <JavaScriptCore/JSModuleNamespaceObject.h>
#include <JavaScriptCore/ModuleRegistryEntry.h>
#include <JavaScriptCore/SyntheticModuleRecord.h>
#include <JavaScriptCore/IteratorOperations.h>
#include "JavaScriptCore/Completion.h"
#include "JavaScriptCore/JSNativeStdFunction.h"
#include <wtf/ScopedLambda.h>
#include "JSCommonJSExtensions.h"

#include "PathInlines.h"
#include "ZigGlobalObject.h"
#include "headers.h"
#include "ErrorCode.h"
#include "VectorSizeLimit.h"
#include "BunString.h"

#include "GeneratedNodeModuleModule.h"
#include "GeneratedResolverJsc.h"
#include "GeneratedSourcemap.h"

namespace Bun {

using namespace JSC;

JSC_DECLARE_HOST_FUNCTION(jsFunctionNodeModuleModuleConstructor);

JSC_DECLARE_CUSTOM_GETTER(getterRequireFunction);
JSC_DECLARE_CUSTOM_SETTER(setterRequireFunction);

extern "C" JSC::EncodedJSValue Bun__NodeModule__builtinModules(JSC::JSGlobalObject*);

JSC_DEFINE_HOST_FUNCTION(jsFunctionNodeModuleModuleCall,
    (JSC::JSGlobalObject * globalObject,
        JSC::CallFrame* callFrame))
{
    return JSValue::encode(jsUndefined());
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionNodeModuleModuleConstructor,
    (JSC::JSGlobalObject * globalObject,
        JSC::CallFrame* callFrame))
{

    // In node, this is supposed to be the actual CommonJSModule constructor.
    // We are cutting a huge corner by not doing all that work.
    // This code is only to support babel.
    auto& vm = JSC::getVM(globalObject);
    JSString* idString = JSC::jsString(vm, WTF::String("."_s));

    JSString* dirname = jsEmptyString(vm);

    // TODO: handle when JSGlobalObject !== Zig::GlobalObject, such as in node:vm
    Structure* structure = static_cast<Zig::GlobalObject*>(globalObject)
                               ->CommonJSModuleObjectStructure();

    // TODO: handle ShadowRealm, node:vm, new.target, subclasses
    JSValue idValue = callFrame->argument(0);
    JSValue parentValue = callFrame->argument(1);

    auto scope = DECLARE_THROW_SCOPE(vm);
    if (idValue.isString()) {
        idString = idValue.toString(globalObject);
        RETURN_IF_EXCEPTION(scope, {});

        auto index = idString->tryGetValue()->reverseFind('/', idString->length());

        if (index != WTF::notFound) {
            dirname = JSC::jsSubstring(globalObject, idString, 0, index);
            RETURN_IF_EXCEPTION(scope, {});
        }
    }

    auto* out = Bun::JSCommonJSModule::create(vm, structure, idString, jsNull(),
        dirname, SourceCode());
    // A module made in a Bun.ModuleGraph's context is that graph's: what it requires and compiles
    // loads into the graph, over the graph's `globals`.
    out->setModuleGraph(vm, Bun::currentModuleGraph(defaultGlobalObject(globalObject)));

    if (!parentValue.isUndefined()) {
        out->putDirect(vm, JSC::Identifier::fromString(vm, "parent"_s), parentValue,
            0);
    }

    out->putDirect(vm, JSC::Identifier::fromString(vm, "exports"_s),
        JSC::constructEmptyObject(globalObject), 0);

    return JSValue::encode(out);
}

extern "C" JSC::EncodedJSValue Bun__NodeModule__createRequire(JSC::JSGlobalObject* globalObject, JSC::EncodedJSValue thisValue, const BunString* filename)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    // Called in a Bun.ModuleGraph's context: that graph's require().
    JSObject* require = Bun::JSCommonJSModule::createBoundRequireFunction(vm, globalObject, filename->toWTFString(), Bun::currentModuleGraph(defaultGlobalObject(globalObject)));
    if (Bun::hasCompiledModules()) [[unlikely]] {
        RETURN_IF_EXCEPTION(scope, {});
        Bun::didCreateRequire(vm, JSValue::decode(thisValue), require);
    }
    RELEASE_AND_RETURN(scope, JSValue::encode(require));
}

extern "C" JSC::EncodedJSValue Bun__NodeModule__filenameOfModule(JSC::JSGlobalObject*, JSC::EncodedJSValue value)
{
    auto* module = dynamicDowncast<Bun::JSCommonJSModule>(JSValue::decode(value));
    return module ? JSValue::encode(module->filename()) : JSC::encodedJSValue();
}

JSC_DEFINE_CUSTOM_GETTER(nodeModuleResolveFilename,
    (JSGlobalObject * lexicalGlobalObject,
        EncodedJSValue thisValue,
        PropertyName propertyName))
{
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    if (globalObject->hasOverriddenModuleResolveFilenameFunction) [[unlikely]] {
        return JSValue::encode(globalObject->m_moduleResolveFilenameOverride.get());
    }
    return JSValue::encode(
        globalObject->m_moduleResolveFilenameFunction.getInitializedOnMainThread(
            globalObject));
}

JSC_DEFINE_CUSTOM_SETTER(setNodeModuleResolveFilename,
    (JSGlobalObject * lexicalGlobalObject,
        EncodedJSValue thisValue, EncodedJSValue encodedValue,
        PropertyName propertyName))
{
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto value = JSValue::decode(encodedValue);
    bool isOriginal = false;
    if (value.isCallable()) {
        JSC::CallData callData = JSC::getCallData(value);

        if (callData.type == JSC::CallData::Type::Native) {
            if (callData.native.function.untaggedPtr() == &jsFunctionResolveFileName) {
                isOriginal = true;
            }
        }
    }

    auto scope = DECLARE_THROW_SCOPE(lexicalGlobalObject->vm());
    Bun::willChangeRequireOverride(globalObject, JSC::AOT::RequireOverride::ResolveFilename, !isOriginal);
    RETURN_IF_EXCEPTION(scope, false);

    if (isOriginal) {
        globalObject->hasOverriddenModuleResolveFilenameFunction = false;
        globalObject->m_moduleResolveFilenameOverride.clear();
    } else {
        globalObject->m_moduleResolveFilenameOverride.set(
            lexicalGlobalObject->vm(), globalObject, value);
        globalObject->hasOverriddenModuleResolveFilenameFunction = true;
    }

    return true;
}

// These two setters are only used if you directly hit
// `Module.prototype.require` or `module.require`. When accessing the cjs
// require argument, this is a bound version of `require`, which calls into the
// overridden one.
//
// This require function also intentionally does not have .resolve on it, nor
// does it have any of the other properties.
//
// Note: allowing require to be overridable at all is only needed for Next.js to
// work (they do Module.prototype.require = ...)

JSC_DEFINE_CUSTOM_GETTER(getterRequireFunction,
    (JSC::JSGlobalObject * globalObject,
        JSC::EncodedJSValue thisValue, JSC::PropertyName))
{
    return JSValue::encode(globalObject->getDirect(
        globalObject->vm(), WebCore::clientData(globalObject->vm())->builtinNames().overridableRequirePrivateName()));
}

JSC_DEFINE_CUSTOM_SETTER(setterRequireFunction,
    (JSC::JSGlobalObject * globalObject,
        JSC::EncodedJSValue thisValue,
        JSC::EncodedJSValue value,
        JSC::PropertyName propertyName))
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    Bun::willChangeRequireOverride(globalObject, JSC::AOT::RequireOverride::RequireFunction, true);
    RETURN_IF_EXCEPTION(scope, false);
    globalObject->putDirect(globalObject->vm(),
        WebCore::clientData(globalObject->vm())
            ->builtinNames()
            .overridableRequirePrivateName(),
        JSValue::decode(value), 0);
    return true;
}

static JSValue getModuleCacheObject(VM& vm, JSObject* moduleObject)
{
    // See getBuiltinModulesObject for why this needs a top exception scope.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* globalObject = uncheckedDowncast<Zig::GlobalObject>(moduleObject->globalObject());
    JSValue cache = Bun::requireCacheOf(globalObject, Bun::testFileModuleGraph(globalObject), nullptr);
    // An executable compiled ahead of time whose code never names the cache lacks the function that makes it. Its own files are never listed, so the cache is empty.
    if (!cache && vm.hasCompiledCode() && scope.tryClearException())
        return JSC::constructEmptyObject(globalObject);
    RETURN_IF_EXCEPTION(scope, {});
    return cache;
}

static JSValue getModuleExtensionsObject(VM& vm, JSObject* moduleObject)
{
    return uncheckedDowncast<Zig::GlobalObject>(moduleObject->globalObject())
        ->lazyRequireExtensionsObject();
}

static JSValue getModuleDebugObject(VM& vm, JSObject* moduleObject)
{
    return JSC::constructEmptyObject(moduleObject->globalObject());
}

static JSValue getPathCacheObject(VM& vm, JSObject* moduleObject)
{
    auto* globalObject = defaultGlobalObject(moduleObject->globalObject());
    return JSC::constructEmptyObject(
        vm, globalObject->nullPrototypeObjectStructure());
}

static JSValue getBuiltinModulesObject(VM& vm, JSObject* moduleObject)
{
    // reifyAllStaticProperties calls PropertyCallback builders without checking for exceptions, so check here.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto builtinModules = JSValue::decode(Bun__NodeModule__builtinModules(defaultGlobalObject(moduleObject->globalObject())));
    RETURN_IF_EXCEPTION(scope, {});
    return builtinModules;
}

static JSValue getConstantsObject(VM& vm, JSObject* moduleObject)
{
    auto* globalObject = defaultGlobalObject(moduleObject->globalObject());
    auto* compileCacheStatus = JSC::constructEmptyObject(
        vm, globalObject->nullPrototypeObjectStructure());
    compileCacheStatus->putDirect(vm, JSC::Identifier::fromString(vm, "FAILED"_s),
        JSC::jsNumber(0));
    compileCacheStatus->putDirect(
        vm, JSC::Identifier::fromString(vm, "ENABLED"_s), JSC::jsNumber(1));
    compileCacheStatus->putDirect(
        vm, JSC::Identifier::fromString(vm, "ALREADY_ENABLED"_s),
        JSC::jsNumber(2));
    compileCacheStatus->putDirect(
        vm, JSC::Identifier::fromString(vm, "DISABLED"_s), JSC::jsNumber(3));

    auto* constantsObject = JSC::constructEmptyObject(
        vm, globalObject->nullPrototypeObjectStructure());
    constantsObject->putDirect(
        vm, JSC::Identifier::fromString(vm, "compileCacheStatus"_s),
        compileCacheStatus);
    return constantsObject;
}

static JSValue getGlobalPathsObject(VM& vm, JSObject* moduleObject)
{
    // See getBuiltinModulesObject for why this needs a top exception scope.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* globalPaths = JSC::constructEmptyArray(
        moduleObject->globalObject(),
        static_cast<ArrayAllocationProfile*>(nullptr), 0);
    RETURN_IF_EXCEPTION(scope, {});
    return globalPaths;
}

// Like the _resolveFilename / runMain setters: writing back the default (e.g. copying Module's statics onto a
// subclass, as jest-runtime does) is not an override.
// A wrapper that is not the default is a string compiled around every CommonJS module.
static void setModuleWrapper(Zig::GlobalObject* global, JSC::ThrowScope& scope, String&& start, String&& end)
{
    bool isOverride = start != commonJSDefaultWrapperStart || end != commonJSDefaultWrapperEnd;
    // A compiled program that runs nothing but its own code compiles no module from text: the wrapper goes around nothing.
    if (isOverride && !Bun::isCodeGenerationDisallowedByCompiledProgram()) [[unlikely]] {
        THROW_AND_RETURN_IF_CODE_GENERATION_FROM_STRINGS_IS_STRICT(global, scope);
    }
    global->hasOverriddenModuleWrapper = isOverride;
    global->m_moduleWrapperStart = WTF::move(start);
    global->m_moduleWrapperEnd = WTF::move(end);
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionSetCJSWrapperItem, (JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    JSValue a = callFrame->argument(0);
    JSValue b = callFrame->argument(1);
    Zig::GlobalObject* global = defaultGlobalObject(globalObject);
    String aString = a.toWTFString(globalObject);
    RETURN_IF_EXCEPTION(scope, {});
    String bString = b.toWTFString(globalObject);
    RETURN_IF_EXCEPTION(scope, {});
    setModuleWrapper(global, scope, WTF::move(aString), WTF::move(bString));
    RETURN_IF_EXCEPTION(scope, {});
    return JSC::JSValue::encode(JSC::jsUndefined());
}

JSC_DEFINE_CUSTOM_GETTER(nodeModuleWrapper,
    (JSGlobalObject * global,
        EncodedJSValue thisValue,
        PropertyName propertyName))
{
    // This does not cache anything because it is assumed nobody reads it more than once.
    VM& vm = global->vm();
    JSC::JSFunction* cb = JSC::JSFunction::create(vm, global, WebCore::commonJSGetWrapperArrayProxyCodeGenerator(vm), global);
    JSC::CallData callData = JSC::getCallData(cb);

    JSC::MarkedArgumentBuffer args;
    args.append(JSFunction::create(
        vm, global, 1, "onMutate"_s,
        jsFunctionSetCJSWrapperItem, JSC::ImplementationVisibility::Public,
        JSC::NoIntrinsic));
    args.append(jsString(vm, String(commonJSDefaultWrapperStart)));
    args.append(jsString(vm, String(commonJSDefaultWrapperEnd)));

    auto scope = DECLARE_THROW_SCOPE(vm);
    NakedPtr<JSC::Exception> returnedException = nullptr;
    auto result = JSC::profiledCall(global, JSC::ProfilingReason::API, cb, callData, JSC::jsUndefined(), args, returnedException);
    if (returnedException) {
        // The builtin does not throw on its own; what comes back is a
        // termination (or stack exhaustion) that the getter's caller must see.
        JSC::throwException(global, scope, returnedException.get());
        return {};
    }
    ASSERT(result.isCell());
    return JSC::JSValue::encode(result);
}

JSC_DEFINE_CUSTOM_SETTER(setNodeModuleWrapper,
    (JSGlobalObject * lexicalGlobalObject,
        EncodedJSValue thisValue, EncodedJSValue encodedValue,
        PropertyName propertyName))
{
    auto v = JSValue::decode(encodedValue);
    if (!v.isObject()) return false;
    auto o = v.getObject();
    if (!o) return false;

    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);

    auto scope = DECLARE_THROW_SCOPE(lexicalGlobalObject->vm());
    auto a = o->getIndex(globalObject, 0);
    RETURN_IF_EXCEPTION(scope, false);
    auto b = o->getIndex(globalObject, 1);
    RETURN_IF_EXCEPTION(scope, false);
    auto astring = a.toWTFString(globalObject);
    RETURN_IF_EXCEPTION(scope, false);
    auto bstring = b.toWTFString(globalObject);
    RETURN_IF_EXCEPTION(scope, false);

    setModuleWrapper(globalObject, scope, WTF::move(astring), WTF::move(bstring));
    RETURN_IF_EXCEPTION(scope, false);
    return true;
}

static JSValue getModulePrototypeObject(VM& vm, JSObject* moduleObject)
{
    auto* globalObject = defaultGlobalObject(moduleObject->globalObject());
    auto prototype = constructEmptyObject(globalObject, globalObject->objectPrototype(), 2);

    prototype->putDirectCustomAccessor(
        vm, WebCore::clientData(vm)->builtinNames().requirePublicName(),
        JSC::CustomGetterSetter::create(vm, getterRequireFunction,
            setterRequireFunction),
        0);

    Bun::putDirectNamed(vm, prototype, "_compile"_s, globalObject->modulePrototypeUnderscoreCompileFunction());

    return prototype;
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionLoad, (JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    return JSC::JSValue::encode(JSC::jsUndefined());
}

extern "C" void Bun__VirtualMachine__setOverrideModuleRunMainPromise(void* bunVM, JSPromise* promise);
JSC_DEFINE_HOST_FUNCTION(jsFunctionRunMain, (JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto name = callFrame->argument(0).toWTFString(globalObject);
    RETURN_IF_EXCEPTION(scope, {});

    // JSC::loadAndEvaluateModule() takes a key.
    auto key = globalObject->moduleLoader()->resolve(globalObject, JSC::Identifier::fromString(vm, name), {}, nullptr, /* useImportMap */ true);
    RETURN_IF_EXCEPTION(scope, {});

    auto* promise = JSC::loadAndEvaluateModule(globalObject, key.string(), nullptr, nullptr);
    RETURN_IF_EXCEPTION(scope, {});
    Bun__VirtualMachine__setOverrideModuleRunMainPromise(defaultGlobalObject(globalObject)->bunVM(), promise);

    return JSC::JSValue::encode(JSC::jsUndefined());
}

JSC_DEFINE_CUSTOM_GETTER(moduleRunMain,
    (JSGlobalObject * lexicalGlobalObject,
        EncodedJSValue thisValue,
        PropertyName propertyName))
{
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);

    return JSValue::encode(
        globalObject->m_moduleRunMainFunction.getInitializedOnMainThread(
            globalObject));
}

extern "C" void Bun__VirtualMachine__setOverrideModuleRunMain(void* bunVM, bool isOriginal);
extern "C" JSC::EncodedJSValue NodeModuleModule__callOverriddenRunMain(Zig::GlobalObject* global, JSValue argv1)
{
    auto& vm = JSC::getVM(global);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue overrideHandler = global->m_moduleRunMainFunction.get(global);
    auto callData = JSC::getCallData(overrideHandler);
    if (callData.type == JSC::CallData::Type::None) {
        throwException(global, scope, createNotAFunctionError(global, overrideHandler));
        return {};
    }
    MarkedArgumentBuffer args;
    args.append(argv1);
    RELEASE_AND_RETURN(scope, JSC::JSValue::encode(JSC::profiledCall(global, JSC::ProfilingReason::API, overrideHandler, callData, global, args)));
}

JSC_DEFINE_CUSTOM_SETTER(setModuleRunMain,
    (JSGlobalObject * lexicalGlobalObject,
        EncodedJSValue thisValue, EncodedJSValue encodedValue,
        PropertyName propertyName))
{
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto value = JSValue::decode(encodedValue);
    if (value.isCell()) {
        bool isOriginal = false;
        if (value.isCallable()) {
            JSC::CallData callData = JSC::getCallData(value);
            if (callData.type == JSC::CallData::Type::Native) {
                if (callData.native.function.untaggedPtr() == &jsFunctionRunMain) {
                    isOriginal = true;
                }
            }
        }
        Bun__VirtualMachine__setOverrideModuleRunMain(globalObject->bunVM(), !isOriginal);
        globalObject->m_moduleRunMainFunction.set(
            lexicalGlobalObject->vm(), globalObject, value.asCell());
    }

    return true;
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionPreloadModules,
    (JSGlobalObject * globalObject,
        JSC::CallFrame* callFrame))
{
    return JSC::JSValue::encode(JSC::jsUndefined());
}

// Empty if the export stays as it is.
static JSValue changedBuiltinExport(JSGlobalObject* globalObject, JSObject* exports, const Identifier& name, JSValue current)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());

    PropertySlot slot(exports, PropertySlot::InternalMethodType::Get);
    bool isOwn = exports->methodTable()->getOwnPropertySlot(exports, globalObject, name, slot);
    RETURN_IF_EXCEPTION(scope, {});
    if (isOwn) {
        JSValue value = slot.getValue(globalObject, name);
        RETURN_IF_EXCEPTION(scope, {});
        if (value == current)
            return {};
        if (!value.isObject()) {
            // process.title is another string each time it is read.
            bool isSameValue = sameValue(globalObject, value, current);
            RETURN_IF_EXCEPTION(scope, {});
            return isSameValue ? JSValue() : value;
        }
        // Module.wrapper is another object each time it is read.
        if (slot.isCustom()) {
            JSValue again = slot.getValue(globalObject, name);
            RETURN_IF_EXCEPTION(scope, {});
            if (again != value)
                return {};
        }
        return value;
    }

    JSValue inherited = exports->get(globalObject, name);
    RETURN_IF_EXCEPTION(scope, {});
    if (inherited == current)
        return {};
    // exportObjectProperties() binds the methods that an object inherits. Other exports were the object's own.
    auto* bound = dynamicDowncast<JSBoundFunction>(current);
    if (!bound || bound->boundThis() != exports)
        return jsUndefined();
    if (inherited == bound->targetFunction())
        return {};
    if (!inherited.isCallable())
        return inherited;
    RELEASE_AND_RETURN(scope, bindInheritedMethod(globalObject, exports, name, asObject(inherited)));
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionSyncBuiltinESMExports,
    (JSGlobalObject * globalObject,
        JSC::CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    // The getters of a module can load other modules.
    MarkedArgumentBuffer records;
    auto* mocks = defaultGlobalObject(globalObject)->onLoadPlugins.virtualModules.get();
    for (auto& entry : testFileModuleLoader(defaultGlobalObject(globalObject))->moduleMap().values()) {
        auto* record = entry->record() ? dynamicDowncast<SyntheticModuleRecord>(entry->record()) : nullptr;
        if (!record || !record->moduleEnvironmentMayBeNull())
            continue;
        String key = record->moduleKey().string();
        if (!key.startsWith("node:"_s) || (mocks && (mocks->contains(key) || mocks->contains(key.substring("node:"_s.length())))))
            continue;
        records.append(record);
    }

    for (size_t i = 0; i < records.size(); i++) {
        auto* record = uncheckedDowncast<SyntheticModuleRecord>(records.at(i).asCell());
        auto* moduleNamespace = record->getModuleNamespace(globalObject);
        RETURN_IF_EXCEPTION(scope, {});
        JSValue defaultExport = moduleNamespace->get(globalObject, vm.propertyNames->defaultKeyword);
        RETURN_IF_EXCEPTION(scope, {});
        auto* exports = defaultExport.getObject();
        if (!exports)
            continue;

        auto* environment = record->moduleEnvironment();
        for (auto& exportEntry : record->exportEntries().values()) {
            const auto& name = exportEntry.exportName;
            if (name == vm.propertyNames->defaultKeyword)
                continue;
            SymbolTableEntry::Fast variable = environment->symbolTable()->get(name.impl());
            // An export that nothing has read yet is read off the object later.
            JSValue current = variable.isNull() ? JSValue() : environment->variableAt(variable.scopeOffset()).get();
            if (!current)
                continue;

            JSValue value = changedBuiltinExport(globalObject, exports, name, current);
            RETURN_IF_EXCEPTION(scope, {});
            if (!value)
                continue;
            moduleNamespace->overrideExportValue(globalObject, name, value);
            RETURN_IF_EXCEPTION(scope, {});
        }
    }
#if ENABLE(AOT)
    if (vm.hasCompiledCode()) {
        JSC::AOT::syncBuiltinExports(globalObject, [&](JSObject* exports, const Identifier& name, JSValue current) {
            return changedBuiltinExport(globalObject, exports, name, current);
        });
        RETURN_IF_EXCEPTION(scope, {});
    }
#endif
    return JSC::JSValue::encode(JSC::jsUndefined());
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionRegister, (JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    return JSC::JSValue::encode(JSC::jsUndefined());
}

static JSValue getModuleObject(VM& vm, JSObject* moduleObject)
{
    return moduleObject;
}

/* Source for NodeModuleModule.lut.h
@begin nodeModuleObjectTable
_cache                  getModuleCacheObject              PropertyCallback
_debug                  getModuleDebugObject              PropertyCallback
_extensions             getModuleExtensionsObject         PropertyCallback
_findPath                jsFunctionFindPath               Function 3
_initPaths              JSBuiltin                         Function|Builtin 0
_load                   jsFunctionLoad                    Function 1
_nodeModulePaths        &Bun::Bindgen::Generated::ResolverJsc::jsNodeModulePaths Function 1
_pathCache              getPathCacheObject                PropertyCallback
_preloadModules         jsFunctionPreloadModules          Function 0
_resolveFilename        nodeModuleResolveFilename         CustomAccessor
_resolveLookupPaths     jsFunctionResolveLookupPaths      Function 2
_stat                   &Bun::Bindgen::Generated::NodeModuleModule::jsStat Function 1
builtinModules          getBuiltinModulesObject           PropertyCallback
constants               getConstantsObject                PropertyCallback
createRequire           jsFunctionNodeModuleCreateRequire Function 1
enableCompileCache      jsFunctionEnableCompileCache      Function 1
findSourceMap           Bun::Bindgen::Generated::Sourcemap::jsFindSourceMap Function 1
flushCompileCache       jsFunctionFlushCompileCache       Function 0
getCompileCacheDir      jsFunctionGetCompileCacheDir      Function 0
globalPaths             getGlobalPathsObject              PropertyCallback
isBuiltin               jsFunctionIsBuiltinModule         Function 1
prototype               getModulePrototypeObject          DontEnum|DontDelete|PropertyCallback
register                jsFunctionRegister                Function 1
runMain                 moduleRunMain                        CustomAccessor
SourceMap               Bun::Bindgen::Generated::Sourcemap::getSourceMapConstructor PropertyCallback
syncBuiltinESMExports   jsFunctionSyncBuiltinESMExports   Function 0
wrap                    jsFunctionWrap                    Function 1
wrapper                 nodeModuleWrapper                 CustomAccessor
Module                  getModuleObject                   PropertyCallback
@end
*/
#include "NodeModuleModule.lut.h"

class JSModuleConstructor : public JSC::InternalFunction {
    using Base = JSC::InternalFunction;

public:
    DECLARE_EXPORT_INFO;
    static constexpr JSC::DestructionMode needsDestruction = DoesNotNeedDestruction;
    static constexpr unsigned StructureFlags = Base::StructureFlags | HasStaticPropertyTable;

    static JSC::Structure* createStructure(JSC::VM& vm,
        JSC::JSGlobalObject* globalObject,
        JSC::JSValue prototype)
    {
        ASSERT(globalObject);
        return Bun::createClassStructure(vm, globalObject, prototype, JSC::TypeInfo(JSC::InternalFunctionType, StructureFlags), info());
    }

    template<typename CellType, JSC::SubspaceAccess>
    static JSC::GCClient::IsoSubspace* subspaceFor(JSC::VM& vm)
    {
        STATIC_ASSERT_ISO_SUBSPACE_SHARABLE(JSModuleConstructor, Base);
        return &vm.internalFunctionSpace();
    }

    static JSModuleConstructor* create(JSC::VM& vm,
        Zig::GlobalObject* globalObject)
    {
        auto* structure = createStructure(vm, globalObject, globalObject->functionPrototype());

        auto* moduleConstructor = new (NotNull, JSC::allocateCell<JSModuleConstructor>(vm))
            JSModuleConstructor(vm, structure);
        moduleConstructor->finishCreation(vm);
        return moduleConstructor;
    }

private:
    JSModuleConstructor(JSC::VM& vm, JSC::Structure* structure)
        : Base(vm, structure, jsFunctionNodeModuleModuleCall,
              jsFunctionNodeModuleModuleConstructor)
    {
    }

    void finishCreation(JSC::VM& vm)
    {
        Base::finishCreation(vm, 1, "Module"_s,
            PropertyAdditionMode::WithoutStructureTransition);
    }
};

const JSC::ClassInfo JSModuleConstructor::s_info = {
    "Module"_s, &Base::s_info, &nodeModuleObjectTable, nullptr,
    CREATE_METHOD_TABLE(JSModuleConstructor)
};

void addNodeModuleConstructorProperties(JSC::VM& vm,
    Zig::GlobalObject* globalObject)
{
    globalObject->m_nodeModuleConstructor.initLater(
        [](const Zig::GlobalObject::Initializer<JSObject>& init) {
            JSObject* moduleConstructor = JSModuleConstructor::create(
                init.vm, static_cast<Zig::GlobalObject*>(init.owner));
            init.set(moduleConstructor);
            if (init.vm.hasCompiledCode()) [[unlikely]]
                JSC::AOT::hostDidCreateNodeModule(init.owner, moduleConstructor);
        });

    globalObject->m_moduleRunMainFunction.initLater(
        [](const Zig::GlobalObject::Initializer<JSCell>& init) {
            JSFunction* runMainFunction = JSFunction::create(
                init.vm, init.owner, 2, "runMain"_s,
                jsFunctionRunMain, JSC::ImplementationVisibility::Public,
                JSC::NoIntrinsic);
            init.set(runMainFunction);
        });

    globalObject->m_moduleResolveFilenameFunction.initLater(
        [](const Zig::GlobalObject::Initializer<JSFunction>& init) {
            JSFunction* resolveFilenameFunction = JSFunction::create(
                init.vm, init.owner, 2, "_resolveFilename"_s,
                jsFunctionResolveFileName, JSC::ImplementationVisibility::Public,
                JSC::NoIntrinsic);
            init.set(resolveFilenameFunction);
        });

    globalObject->m_modulePrototypeUnderscoreCompileFunction.initLater(
        [](const Zig::GlobalObject::Initializer<JSFunction>& init) {
            JSFunction* resolveFilenameFunction = JSFunction::create(
                init.vm, init.owner, 2, "_compile"_s,
                functionJSCommonJSModule_compile, JSC::ImplementationVisibility::Public,
                JSC::NoIntrinsic);
            init.set(resolveFilenameFunction);
        });

    globalObject->m_commonJSRequireESMFromHijackedExtensionFunction.initLater(
        [](const Zig::GlobalObject::Initializer<JSFunction>& init) {
            JSC::JSFunction* requireESM = JSC::JSFunction::create(init.vm, init.owner, commonJSRequireESMFromHijackedExtensionCodeGenerator(init.vm), init.owner);
            init.set(requireESM);
        });

    globalObject->m_lazyRequireExtensionsObject.initLater(
        [](const Zig::GlobalObject::Initializer<Bun::JSCommonJSExtensions>& init) {
            JSC::VM& vm = init.vm;
            JSC::JSGlobalObject* globalObject = init.owner;

            init.set(JSCommonJSExtensions::create(vm, globalObject, JSCommonJSExtensions::createStructure(vm, globalObject, globalObject->nullPrototype())));
        });
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionIsModuleResolveFilenameSlowPathEnabled,
    (JSGlobalObject * globalObject,
        CallFrame* callframe))
{
    return JSValue::encode(
        jsBoolean(defaultGlobalObject(globalObject)
                ->hasOverriddenModuleResolveFilenameFunction));
}

extern "C" bool Bun__streamIterEnabled();

// $cpp("NodeModuleModule.cpp", "createStreamIterEnabledFlag"): the write-once
// `--experimental-stream-iter` CLI bit, so builtins don't have to consult the
// user-mutable `process.execArgv`.
JSC::JSValue createStreamIterEnabledFlag(Zig::GlobalObject*)
{
    return JSC::jsBoolean(Bun__streamIterEnabled());
}

} // namespace Bun

namespace Zig {
JSC::JSObject* generateNativeModule_NodeModule(JSC::JSGlobalObject* lexicalGlobalObject,
    JSC::Identifier moduleKey,
    Vector<JSC::Identifier, 4>& exportNames,
    JSC::MarkedArgumentBuffer& exportValues)
{
    Zig::GlobalObject* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto& vm = JSC::getVM(globalObject);
    auto* constructor = globalObject->m_nodeModuleConstructor.getInitializedOnMainThread(globalObject);

    // The exports are the static table's enumerable entries, not the constructor's own properties (`length`,
    // `name`, `prototype`, whatever user code assigned onto Module).
    PropertyNameArrayBuilder properties(vm, PropertyNameMode::Strings, PrivateSymbolMode::Exclude);
    for (const auto& entry : Bun::nodeModuleObjectTableValues) {
        if (entry.attributes() & PropertyAttribute::DontEnum)
            continue;
        properties.add(Identifier::fromString(vm, entry.m_key));
    }

    return exportObjectProperties(globalObject, constructor, properties, exportNames, exportValues);
}

} // namespace Zig

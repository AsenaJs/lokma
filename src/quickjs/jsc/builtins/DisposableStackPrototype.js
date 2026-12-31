@linkTimeConstant
function getDisposeMethod(value)
{
    if (@isUndefinedOrNull(value))
        return @undefined;
    if (!@isObject(value))
        @throwTypeError("Disposable value must be an object, null, or undefined");
    var method = value.@@dispose;
    if (@isUndefinedOrNull(method))
        @throwTypeError("@@dispose must not be undefined or null");
    if (!@isCallable(method))
        @throwTypeError("@@dispose must be callable");
    return method;
}

@linkTimeConstant
function getAsyncDisposeMethod(value)
{
    if (@isUndefinedOrNull(value))
        return @undefined;
    if (!@isObject(value))
        @throwTypeError("Disposable value must be an object, null, or undefined");
    var method = value.@@asyncDispose;
    if (!@isUndefinedOrNull(method)) {
        if (!@isCallable(method))
            @throwTypeError("@@asyncDispose must be callable");
        return method;
    }
    var syncMethod = value.@@dispose;
    if (@isUndefinedOrNull(syncMethod))
        @throwTypeError("@@asyncDispose and @@dispose must not be undefined or null");
    if (!@isCallable(syncMethod))
        @throwTypeError("@@dispose must be callable");
    return function () {
        try {
            syncMethod.@call(value);
        } catch (error) {
            return @newRejectedPromise(error);
        }
        return @newResolvedPromise(@undefined);
    };
}

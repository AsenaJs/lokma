function apply(target, receiver, list)
{
    if (!@isCallable(target))
        @throwTypeError("Reflect.apply requires the first argument be a function");
    if (!@isObject(list))
        @throwTypeError("Reflect.apply requires the third argument be an object");
    return @tailApply(target, receiver, list);
}

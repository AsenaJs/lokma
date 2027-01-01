function forEach(callback)
{
    if (!@isSet(this))
        @throwTypeError("Set operation called on non-Set object");
    if (!@isCallable(callback))
        @throwTypeError("Set.prototype.forEach callback must be a function");
    var receiver = @argument(1);
    var place = 0;
    for (var storage = @setStorage(this); ; ) {
        storage = @setIterationNext(storage, place);
        if (storage === @orderedHashTableSentinel)
            return;
        place = @setIterationEntry(storage) + 1;
        var key = @setIterationEntryKey(storage);
        callback.@call(receiver, key, key, this);
    }
}

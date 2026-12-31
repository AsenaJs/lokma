function forEach(callback)
{
    if (!@isMap(this))
        @throwTypeError("Map operation called on non-Map object");
    if (!@isCallable(callback))
        @throwTypeError("Map.prototype.forEach callback must be a function");
    var receiver = @argument(1);
    var place = 0;
    for (var storage = @mapStorage(this); ; ) {
        storage = @mapIterationNext(storage, place);
        if (storage === @orderedHashTableSentinel)
            return;
        place = @mapIterationEntry(storage) + 1;
        var key = @mapIterationEntryKey(storage);
        callback.@call(receiver, @mapIterationEntryValue(storage), key, this);
    }
}

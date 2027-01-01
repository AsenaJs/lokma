function from(items)
{
    var mapper = @argument(1), receiver;
    if (mapper !== @undefined) {
        if (!@isCallable(mapper))
            @throwTypeError("Array.from requires that the second argument, when provided, be a function");
        receiver = @argument(2);
    }
    var source = @toObject(items, "Array.from requires an array-like object - not null or undefined");
    if (mapper === @undefined) {
        var copy = @arrayFromFastWithoutMapFn(this, source);
        if (copy)
            return copy;
    }
    var made, index = 0;
    var open = items.@@iterator;
    if (!@isUndefinedOrNull(open)) {
        if (!@isCallable(open))
            @throwTypeError("Array.from requires that the property of the first argument, items[Symbol.iterator], when exists, be a function");
        made = this !== @Array && @isConstructor(this) ? new this() : [];
        var iterator = open.@call(items);
        if (!@isObject(iterator))
            @throwTypeError("Iterator result interface is not an object.");
        var next = iterator.next;
        for (; ; index++) {
            var step = @iteratorGenericNext(next, iterator);
            if (step.done)
                break;
            var element = step.value;
            try {
                if (index >= @MAX_SAFE_INTEGER)
                    @throwTypeError("Length exceeded the maximum array length");
                if (mapper !== @undefined)
                    element = mapper.@call(receiver, element, index);
                @putByValDirect(made, index, element);
            } catch (error) {
                try {
                    @iteratorGenericClose(iterator);
                } catch { }
                throw error;
            }
        }
        made.length = index;
        return made;
    }
    var length = @toLength(source.length);
    made = this !== @Array && @isConstructor(this) ? new this(length) : @newArrayWithSize(length);
    for (; index < length; index++) {
        var value = source[index];
        if (mapper !== @undefined)
            value = mapper.@call(receiver, value, index);
        @putByValDirect(made, index, value);
    }
    made.length = length;
    return made;
}

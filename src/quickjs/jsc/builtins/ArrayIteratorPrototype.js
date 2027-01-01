function next()
{
    if (!@isArrayIterator(this))
        @throwTypeError("%ArrayIteratorPrototype%.next requires that |this| be an Array Iterator instance");
    var index = @getArrayIteratorInternalField(this, @arrayIteratorFieldIndex);
    if (index === -1)
        return { value: @undefined, done: true };
    var list = @getArrayIteratorInternalField(this, @arrayIteratorFieldIteratedObject);
    if (@isTypedArrayView(list) && @isDetached(list))
        @throwTypeError("Underlying ArrayBuffer has been detached from the view or out-of-bounds");
    return @arrayIteratorNextHelper.@call(this, list, @getArrayIteratorInternalField(this, @arrayIteratorFieldKind), index);
}

@linkTimeConstant
function arrayIteratorNextHelper(list, kind, index)
{
    var length = @isTypedArrayView(list) ? @typedArrayLength(list) : @toLength(list.length);
    if (index >= length) {
        @putArrayIteratorInternalField(this, @arrayIteratorFieldIndex, -1);
        return { value: @undefined, done: true };
    }
    if (@getArrayIteratorInternalField(this, @arrayIteratorFieldIndex) !== -1)
        @putArrayIteratorInternalField(this, @arrayIteratorFieldIndex, index + 1);
    if (kind === @iterationKindKey)
        return { value: index, done: false };
    var value = list[index];
    if (kind === @iterationKindEntries)
        value = [index, value];
    return { value, done: false };
}

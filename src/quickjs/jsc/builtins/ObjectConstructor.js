function fromEntries(iterable)
{
    var made = {};
    for (var entry of iterable) {
        if (!@isObject(entry))
            @throwTypeError("Object.fromEntries requires the first iterable parameter yields objects");
        var key = entry[0];
        var value = entry[1];
        @putByValDirect(made, key, value);
    }
    return made;
}

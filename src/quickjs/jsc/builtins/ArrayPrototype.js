function every(callback)
{
    var object = @toObject(this, "Array.prototype.every requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.every callback must be a function");
    var receiver = @argument(1);
    for (var index = 0; index < length; index++) {
        if (index in object && !callback.@call(receiver, object[index], index, object))
            return false;
    }
    return true;
}

function some(callback)
{
    var object = @toObject(this, "Array.prototype.some requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.some callback must be a function");
    var receiver = @argument(1);
    for (var index = 0; index < length; index++) {
        if (index in object && callback.@call(receiver, object[index], index, object))
            return true;
    }
    return false;
}

function forEach(callback)
{
    var object = @toObject(this, "Array.prototype.forEach requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.forEach callback must be a function");
    var receiver = @argument(1);
    for (var index = 0; index < length; index++) {
        if (index in object)
            callback.@call(receiver, object[index], index, object);
    }
}

function map(callback)
{
    var object = @toObject(this, "Array.prototype.map requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.map callback must be a function");
    var receiver = @argument(1);
    var made = @newArrayWithSpecies(length, object);
    for (var index = 0; index < length; index++) {
        if (index in object) {
            var value = callback.@call(receiver, object[index], index, object);
            @putByValDirect(made, index, value);
        }
    }
    return made;
}

@alwaysInline
function filter(callback)
{
    var object = @toObject(this, "Array.prototype.filter requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.filter callback must be a function");
    var receiver = @argument(1);
    var made = @newArrayWithSpecies(0, object);
    var end = 0;
    for (var index = 0; index < length; index++) {
        if (index in object) {
            var value = object[index];
            if (callback.@call(receiver, value, index, object)) {
                @putByValDirect(made, end, value);
                end++;
            }
        }
    }
    return made;
}

function reduce(callback)
{
    var object = @toObject(this, "Array.prototype.reduce requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.reduce callback must be a function");
    var index = 0, result;
    if (@argumentCount() > 1)
        result = @argument(1);
    else {
        while (index < length && !(index in object))
            index++;
        if (index >= length)
            @throwTypeError("reduce of empty array with no initial value");
        result = object[index];
        index++;
    }
    for (; index < length; index++) {
        if (index in object)
            result = callback.@call(@undefined, result, object[index], index, object);
    }
    return result;
}

function reduceRight(callback)
{
    var object = @toObject(this, "Array.prototype.reduceRight requires that |this| not be null or undefined");
    var index = @toLength(object.length) - 1, result;
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.reduceRight callback must be a function");
    if (@argumentCount() > 1)
        result = @argument(1);
    else {
        while (index >= 0 && !(index in object))
            index--;
        if (index < 0)
            @throwTypeError("reduceRight of empty array with no initial value");
        result = object[index];
        index--;
    }
    for (; index >= 0; index--) {
        if (index in object)
            result = callback.@call(@undefined, result, object[index], index, object);
    }
    return result;
}

function find(callback)
{
    var object = @toObject(this, "Array.prototype.find requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.find callback must be a function");
    var receiver = @argument(1);
    for (var index = 0; index < length; index++) {
        var value = object[index];
        if (callback.@call(receiver, value, index, object))
            return value;
    }
}

function findIndex(callback)
{
    var object = @toObject(this, "Array.prototype.findIndex requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.findIndex callback must be a function");
    var receiver = @argument(1);
    for (var index = 0; index < length; index++) {
        if (callback.@call(receiver, object[index], index, object))
            return index;
    }
    return -1;
}

function findLast(callback)
{
    var object = @toObject(this, "Array.prototype.findLast requires that |this| not be null or undefined");
    var index = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.findLast callback must be a function");
    var receiver = @argument(1);
    while (--index >= 0) {
        var value = object[index];
        if (callback.@call(receiver, value, index, object))
            return value;
    }
}

function findLastIndex(callback)
{
    var object = @toObject(this, "Array.prototype.findLastIndex requires that |this| not be null or undefined");
    var index = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.findLastIndex callback must be a function");
    var receiver = @argument(1);
    while (--index >= 0) {
        if (callback.@call(receiver, object[index], index, object))
            return index;
    }
    return -1;
}

@linkTimeConstant
function flatIntoArray(target, source, length, end, depth)
{
    for (var index = 0; index < length; index++) {
        if (index in source) {
            var element = source[index];
            if (depth > 0 && @isArray(element))
                end = @flatIntoArray(target, element, @toLength(element.length), end, depth - 1);
            else {
                if (end >= @MAX_SAFE_INTEGER)
                    @throwTypeError("flatten array exceeds 2**53 - 1");
                @putByValDirect(target, end, element);
                end++;
            }
        }
    }
    return end;
}

function flatMap(callback)
{
    var object = @toObject(this, "Array.prototype.flatMap requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    if (!@isCallable(callback))
        @throwTypeError("Array.prototype.flatMap callback must be a function");
    return @flatIntoArrayWithCallback(@newArrayWithSpecies(0, object), object, length, callback, @argument(1));
}

@linkTimeConstant
function flatIntoArrayWithCallback(target, source, length, callback, receiver)
{
    var end = 0;
    for (var index = 0; index < length; index++) {
        if (index in source) {
            var element = callback.@call(receiver, source[index], index, source);
            if (@isArray(element))
                end = @flatIntoArray(target, element, @toLength(element.length), end, 0);
            else {
                if (end >= @MAX_SAFE_INTEGER)
                    @throwTypeError("flatten array exceeds 2**53 - 1");
                @putByValDirect(target, end, element);
                end++;
            }
        }
    }
    return target;
}

function at(index)
{
    var object = @toObject(this, "Array.prototype.at requires that |this| not be null or undefined");
    var length = @toLength(object.length);
    var place = @toIntegerOrInfinity(index);
    if (place < 0)
        place += length;
    if (place >= 0 && place < length)
        return object[place];
}

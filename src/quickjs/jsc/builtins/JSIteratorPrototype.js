function some(callback)
{
    if (!@isObject(this))
        @throwTypeError("Iterator.prototype.some requires that |this| be an Object.");
    if (!@isCallable(callback)) {
        try {
            @iteratorGenericClose(this);
        } finally {
            @throwTypeError("Iterator.prototype.some callback must be a function.");
        }
    }
    var iterator = this;
    var next = iterator.next;
    var count = 0;
    for (; ; ) {
        var step = @iteratorGenericNext(next, iterator);
        if (step.done)
            return false;
        var value = step.value;
        try {
            var answer = callback.@call(@undefined, value, count++);
        } catch (error) {
            try {
                @iteratorGenericClose(iterator);
            } catch { }
            throw error;
        }
        if (answer) {
            @iteratorGenericClose(iterator);
            return true;
        }
    }
}

function every(callback)
{
    if (!@isObject(this))
        @throwTypeError("Iterator.prototype.every requires that |this| be an Object.");
    if (!@isCallable(callback)) {
        try {
            @iteratorGenericClose(this);
        } finally {
            @throwTypeError("Iterator.prototype.every callback must be a function.");
        }
    }
    var iterator = this;
    var next = iterator.next;
    var count = 0;
    for (; ; ) {
        var step = @iteratorGenericNext(next, iterator);
        if (step.done)
            return true;
        var value = step.value;
        try {
            var answer = callback.@call(@undefined, value, count++);
        } catch (error) {
            try {
                @iteratorGenericClose(iterator);
            } catch { }
            throw error;
        }
        if (!answer) {
            @iteratorGenericClose(iterator);
            return false;
        }
    }
}

function find(callback)
{
    if (!@isObject(this))
        @throwTypeError("Iterator.prototype.find requires that |this| be an Object.");
    if (!@isCallable(callback)) {
        try {
            @iteratorGenericClose(this);
        } finally {
            @throwTypeError("Iterator.prototype.find callback must be a function.");
        }
    }
    var iterator = this;
    var next = iterator.next;
    var count = 0;
    for (; ; ) {
        var step = @iteratorGenericNext(next, iterator);
        if (step.done)
            return;
        var value = step.value;
        try {
            var answer = callback.@call(@undefined, value, count++);
        } catch (error) {
            try {
                @iteratorGenericClose(iterator);
            } catch { }
            throw error;
        }
        if (answer) {
            @iteratorGenericClose(iterator);
            return value;
        }
    }
}

function reduce(callback)
{
    if (!@isObject(this))
        @throwTypeError("Iterator.prototype.reduce requires that |this| be an Object.");
    if (!@isCallable(callback)) {
        try {
            @iteratorGenericClose(this);
        } finally {
            @throwTypeError("Iterator.prototype.reduce reducer argument must be a function.");
        }
    }
    var iterator = this;
    var next = iterator.next;
    var count = 0;
    var result;
    if (@argumentCount() > 1)
        result = @argument(1);
    else {
        var first = @iteratorGenericNext(next, iterator);
        if (first.done)
            @throwTypeError("Iterator.prototype.reduce requires an initial value or an iterator that is not done.");
        result = first.value;
        count = 1;
    }
    for (; ; ) {
        var step = @iteratorGenericNext(next, iterator);
        if (step.done)
            return result;
        var value = step.value;
        try {
            result = callback.@call(@undefined, result, value, count++);
        } catch (error) {
            try {
                @iteratorGenericClose(iterator);
            } catch { }
            throw error;
        }
    }
}

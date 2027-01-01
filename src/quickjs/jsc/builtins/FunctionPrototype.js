function apply(receiver, list)
{
    if (!@isCallable(this))
        @throwTypeError("Function.prototype.apply requires a callable receiver");
    return @tailApply(this, receiver, list);
}

function call(receiver, ...list)
{
    if (!@isCallable(this))
        @throwTypeError("Function.prototype.call requires a callable receiver");
    return @tailApply(this, receiver, list);
}

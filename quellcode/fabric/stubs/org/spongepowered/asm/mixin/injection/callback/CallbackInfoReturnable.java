package org.spongepowered.asm.mixin.injection.callback;

public class CallbackInfoReturnable<R> extends CallbackInfo {
    public R getReturnValue() { throw new UnsupportedOperationException("compile-time stub"); }
}
